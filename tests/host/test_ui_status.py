"""The status strip (owner, 17 Dec 2:04 PM, mock-up approved): Silent, Wi-Fi and battery at 12 o'clock
on every screen. One strip on the top layer, made once; redrawn only when what it shows changes."""
import ctypes, re, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
SRC = (FW / "ui_status.c").read_text()


class Batt(ctypes.Structure):
    _fields_ = [("fill5", ctypes.c_int), ("low", ctypes.c_bool), ("charging", ctypes.c_bool), ("known", ctypes.c_bool)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "lib.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "ui_status_logic.c")], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        L.ui_status_batt.restype = Batt
        L.ui_status_batt.argtypes = [ctypes.c_int, ctypes.c_bool]
        L.ui_status_batt_same.restype = ctypes.c_bool
        L.ui_status_batt_same.argtypes = [Batt, Batt]
        L.ui_status_fill_px.argtypes = [Batt, ctypes.c_int]

    def test_fill_buckets(self):
        b = self.L.ui_status_batt
        self.assertEqual(b(73, False).fill5, 75)
        self.assertEqual(b(100, False).fill5, 100)
        self.assertTrue(self.L.ui_status_batt_same(b(71, False), b(72, False)))    # a wobble redraws nothing
        self.assertFalse(self.L.ui_status_batt_same(b(72, False), b(73, False)))   # 70 -> 75: one step
        self.assertEqual(self.L.ui_status_fill_px(b(50, False), 22), 11)
        self.assertEqual(self.L.ui_status_fill_px(b(-1, False), 22), 0)

    def test_low_and_charging(self):
        b = self.L.ui_status_batt
        self.assertTrue(b(20, False).low)
        self.assertFalse(b(21, False).low)
        self.assertFalse(b(12, True).low)       # charging: green, not red
        self.assertFalse(b(-1, False).known)


class Strip(unittest.TestCase):
    def test_once_on_the_top_layer(self):
        self.assertEqual(SRC.count("lv_layer_top()"), 5)   # the strip, and UI v2's pill with its hidden park and its grey (19 Dec), and "Drawing"'s dots (22 Dec)
        self.assertIn("if (s_strip) return;", SRC)
        nav = (FW / "nav.c").read_text()
        self.assertEqual(len(re.findall(r"\bui_status_init\(\);", nav)), 1)

    def test_silent_follows_silent(self):
        self.assertIn("show(s_silent, sil);", SRC)
        self.assertIn("ui_status_silent(on);", (FW / "avatar.c").read_text())
        self.assertIn("ui_status_silent(audio_incognito());", (FW / "nav.c").read_text())

    def test_state_sources_no_polling(self):
        # one timer only: "Drawing"'s dots going round, paused whenever they aren't shown (22 Dec)
        self.assertEqual(SRC.count("lv_timer_create"), 1)
        self.assertIn("s_dots_timer = lv_timer_create(dots_tick, DOTS_MS, NULL);", SRC)
        self.assertNotIn("esp_timer", SRC)
        s = (FW / "sync.c").read_text()
        self.assertIn("ui_status_wifi(false);", s)
        self.assertIn("ui_status_wifi(true);", s)
        self.assertIn("ui_status_battery(p.ok && p.battery ? p.percent : -1, p.charging);", (FW / "main.c").read_text())

    def test_home_row_gives_way(self):
        a = (FW / "avatar.c").read_text()
        body = a[a.index("void avatar_set_battery("):]
        body = body[:body.index("\n}\n")]
        self.assertNotIn("lv_obj_remove_flag(s_batt, LV_OBJ_FLAG_HIDDEN);", body)
        self.assertIn("ui_status_hold(UI_STATUS_HOLD_VOICE,", a)


if __name__ == "__main__":
    unittest.main()


class StatusNeverStaysStale(unittest.TestCase):
    """Review (17 Dec): a Silent or Wi-Fi change that finds the display busy past 200 ms is drawn by the
    next 2 s battery reading, not lost until the next change."""
    def test(self):
        import os
        u = open(os.path.join(os.path.dirname(__file__), '..', '..', 'firmware', 'main', 'ui_status.c')).read()
        self.assertIn('if (bsp_display_lock(200) != ESP_OK) { s_stale = true; return; }', u)
        self.assertIn('|| !s_drawn_once || s_stale || now_min() != s_d_min) kick();', u)


class OneStatusRow(unittest.TestCase):
    """Owner's photo, 17 Dec 2:23 PM: the drawer's old Wi-Fi / time / battery row drew under the new strip.
    The strip is the only status row; it carries the time, redrawn once a minute."""
    def test(self):
        import os
        M = os.path.join(os.path.dirname(__file__), '..', '..', 'firmware', 'main')
        nav = open(os.path.join(M, 'nav.c')).read()
        u = open(os.path.join(M, 'ui_status.c')).read()
        # the drawer's old status row, hidden since 17 Dec, is gone altogether (28 Dec: never shown)
        for gone in ('build_status_bar', 'status_bar_tick', 's_sb_time', 's_sb_pct', 'nav_bolt_pop'):
            self.assertNotIn(gone, nav)
        self.assertNotIn('nav_bolt_pop', open(os.path.join(M, 'main.c')).read())
        self.assertIn('if (m != s_d_min) {   // once a minute', u)
        self.assertIn('now_min() != s_d_min) kick();', u)
        av = open(os.path.join(M, 'avatar.c')).read()
        self.assertNotIn('lv_obj_remove_flag(s_batt, LV_OBJ_FLAG_HIDDEN);', av)   # home's old row stays hidden


class RecordingDotGone(unittest.TestCase):
    """Owner, 17 Dec 4:10 PM: nothing listens on its own any more, so the recording dot is gone:
    no dot in the strip, no Settings > Appearance > Recording dot row. The battery rest's green dot stays."""
    def test(self):
        import os
        M = os.path.join(os.path.dirname(__file__), '..', '..', 'firmware', 'main')
        nav = open(os.path.join(M, 'nav.c')).read()
        for gone in ('ui_status_rec', 's_recdot', '"Recording dot"', 's_sb_rec'):
            self.assertNotIn(gone, nav)
        for f in ('ui_status.c', 'ui_status.h'):
            src = open(os.path.join(M, f)).read()
            self.assertNotIn('s_rec', src)
            self.assertNotIn('ui_status_rec', src)
        self.assertIn('#define REST_DOT_D 48', open(os.path.join(M, 'avatar.c')).read())


class PluggedInIsWhite(unittest.TestCase):
    """Owner, 17 Dec 4:31 PM: plugged in, the normal battery (fill = level) and a bolt, no green."""
    def test(self):
        import os
        u = open(os.path.join(os.path.dirname(__file__), '..', '..', 'firmware', 'main', 'ui_status.c')).read()
        self.assertIn('uint32_t c = b.low ? C_RED : C_WHITE;', u)
        self.assertIn('lv_obj_set_style_text_color(s_bolt, lv_color_hex(C_WHITE), 0);', u)
        self.assertNotIn('C_GREEN', u)
        self.assertIn('lv_obj_set_width(s_bat_fill, ui_status_fill_px(b, BAT_W - 6));', u)   # the fill is the level


class ClassicStatusBarUnchanged(unittest.TestCase):
    """19 Dec (UI v2's pill, shared ui_status.c): with UI v2 off the strip shows exactly as before,
    the pill stays hidden, and an alert count change redraws nothing."""

    def test_strip_hides_only_in_pill_mode(self):
        self.assertIn("show(s_strip, hold == 0 && !pm);", SRC)
        self.assertIn("bool on = pm && hold == 0 && s_pill_buf && (n > 0 || b.known || sil || dr || *mu)", SRC)   # music's words (27 Dec)
        self.assertIn("show(s_pill, on);", SRC)

    def test_pill_is_made_only_in_pill_mode(self):
        self.assertIn("if (pm && (n != s_d_alerts", SRC)
        self.assertEqual(SRC.count("pill_bake(n, b, sil, dr, mu)"), 1)

    def test_alert_count_kicks_only_in_pill_mode(self):
        self.assertIn("if (s_w_alerts != n) { s_w_alerts = n; if (s_w_pillmode) kick(); }", SRC)

    def test_pill_sits_on_the_top_layer(self):
        self.assertIn("s_pill = lv_image_create(lv_layer_top());", SRC)


class PillNeverTakesTouches(unittest.TestCase):
    """Owner, 19 Dec 1:10 PM (critical): a swipe down from the top in Settings landed on the UI v2 pill
    and opened Alerts, so Settings couldn't be closed. The pill takes no touch at all."""

    def test_pill_is_not_clickable(self):
        self.assertIn("lv_obj_remove_flag(s_pill, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE | LV_OBJ_FLAG_SCROLLABLE);", SRC)
        self.assertNotIn("lv_obj_add_flag(s_pill, LV_OBJ_FLAG_CLICKABLE", SRC)

    def test_pill_has_no_input_handlers(self):
        self.assertNotIn("lv_obj_add_event_cb(s_pill", SRC)
        self.assertNotIn("nav_home_drag_attach(s_pill)", SRC)
        self.assertNotIn("lv_obj_set_ext_click_area(s_pill", SRC)


class PillIsFlat(unittest.TestCase):
    """Owner, 19 Dec 1:11 PM: the UI v2 top pill flat: semi-transparent grey, no bevel, sheen or shadow."""

    def test_flat_grey_look(self):
        # the same flat grey, now its own box under the picture (bare on home, 3:57 PM)
        self.assertIn("lv_obj_set_style_bg_color(s_pill_bg, lv_color_hex(0x3A3A3C), 0);", SRC)
        self.assertIn("lv_obj_set_style_bg_opa(s_pill_bg, PILL_TINT_A, 0);", SRC)
        self.assertIn("#define PILL_TINT_A 179", SRC)


class PillOpensNothing(unittest.TestCase):
    """Owner, 19 Dec 2:29 PM: no tap on the pill; a pull down on home is the way into Alerts."""

    def test_display_only(self):
        # the only finger watched is music's tap (27 Dec), never taken: it ends in the music tap, never in Alerts
        self.assertEqual(len(re.findall(r"lv_indev_add_event_cb\(in, (\w+)", SRC)), 2)
        self.assertEqual(set(re.findall(r"lv_indev_add_event_cb\(in, (\w+)", SRC)), {"music_touch"})
        self.assertNotIn("s_open_alerts()", SRC)
        self.assertNotIn("open();", SRC)
        nav = (FW / "nav.c").read_text()
        self.assertIn("watch_pull_begin();", nav)   # home's pull down is the way into Alerts
