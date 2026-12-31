"""Gesture fixes, 13 Dec 1:30-1:32 PM (owner): chat took several swipes to open on the beta, and
the alerts list went home when he tried to scroll it. drag_logic.c is compiled and run here."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i)]


class Lib(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "drag.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "drag_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.drag_settle_open.argtypes = [ctypes.c_float] * 4
        cls.lib.drag_settle_open.restype = ctypes.c_bool
        cls.lib.watch_pull_y.argtypes = [ctypes.c_int]
        cls.lib.watch_pull_y.restype = ctypes.c_int
        cls.lib.list_refill_needed.argtypes = [ctypes.c_bool, ctypes.c_int, ctypes.c_int, ctypes.c_bool, ctypes.c_bool, ctypes.c_longlong]
        cls.lib.list_refill_needed.restype = ctypes.c_bool


class DragVal(ctypes.Structure):
    _fields_ = [("v", ctypes.c_float), ("lo", ctypes.c_int), ("hi", ctypes.c_int), ("px", ctypes.c_int), ("p", ctypes.c_int)]


class VolumeSlider(Lib):
    """29 Dec 2:45 PM: a volume moves by the finger, never to it, and never from the top edge."""
    def test_by_the_finger_and_back_at_once(self):
        L, d = self.lib, DragVal()
        L.drag_val_begin(ctypes.byref(d), 40, 10, 100, 166, 200)
        self.assertEqual(L.drag_val_move(ctypes.byref(d), 200), 40)      # wherever it landed: as it was
        self.assertEqual(L.drag_val_move(ctypes.byref(d), 283), 85)      # half its travel: half its range
        self.assertEqual(L.drag_val_move(ctypes.byref(d), 460), 100)
        self.assertLess(L.drag_val_move(ctypes.byref(d), 440), 100)      # past the end and back: at once
        L.drag_from_top.restype = ctypes.c_bool
        self.assertEqual([L.drag_from_top(y) for y in (0, 69, 70, 200)], [True, True, False, False])


class AlertsPull(Lib):
    """Owner, 19 Dec 2:32 PM: the pull to Alerts follows the finger (it opened only on the let-go)."""
    def test_follows_1to1_then_stickier_never_past(self):
        y = self.lib.watch_pull_y
        self.assertEqual(y(0), -466)
        self.assertEqual(y(-30), -466)
        self.assertEqual(y(50), -416)                    # 1:1 at first
        prev = -466
        for dy in range(0, 900, 10):
            self.assertGreaterEqual(y(dy), prev)        # never jumps back
            self.assertLessEqual(y(dy), 0)              # never past the top
            prev = y(dy)

    def test_reopen_keeps_the_list(self):
        f = self.lib.list_refill_needed
        self.assertFalse(f(False, 3, 3, True, True, 5000))     # nothing new: no rebuild
        self.assertTrue(f(True, 3, 3, True, True, 5000))       # something came in
        self.assertTrue(f(False, 0, 3, True, True, 5000))      # another page
        self.assertTrue(f(False, 3, 3, False, True, 5000))     # the gradient came back
        self.assertTrue(f(False, 3, 3, True, True, 61000))     # the ages are a minute old


class SettleOpen(Lib):
    D = 466.0

    def open_(self, start, pos, v):
        return self.lib.drag_settle_open(start, pos, v, self.D)

    def test_quarter_opens_even_when_the_speed_reads_slow(self):
        self.assertTrue(self.open_(0, 120, 0.0))      # 26%, the finger stopped (or a stalled frame)
        self.assertFalse(self.open_(0, 100, 0.0))     # 21%: springs back, as before

    def test_quarter_closes_from_open(self):
        self.assertFalse(self.open_(self.D, self.D - 120, 0.0))
        self.assertTrue(self.open_(self.D, self.D - 100, 0.0))

    def test_a_flick_back_wins(self):
        self.assertFalse(self.open_(0, 200, -0.8))    # pulled down 43%, flicked back up: closed
        self.assertTrue(self.open_(self.D, 260, 0.8))  # pushed half shut, flicked open again

    def test_short_flicks_still_go_by_projection(self):
        self.assertTrue(self.open_(0, 40, 0.6))       # a quick short flick opens (iOS)
        self.assertFalse(self.open_(0, 40, 0.1))

    def test_same_as_the_old_rule_without_the_quarter(self):
        # under a quarter, the answer is exactly gp_project's past-half rule
        for pos in (0, 30, 60, 110):
            for v in (-1.0, -0.2, 0.0, 0.2, 0.45, 1.0):
                old = pos + v * 0.998 / 0.002 > self.D / 2
                self.assertEqual(self.open_(0, pos, v), old, (pos, v))


class SwipeOurs(Lib):
    def test_strip_matches_the_home_bar(self):
        w = (FW / "watch.c").read_text()
        self.assertIn("lv_obj_set_pos(s_list_strip, 0, 400);", w)
        self.assertIn("#define DRAG_HOME_STRIP_Y 400", (FW / "drag_logic.h").read_text())


class Wiring(unittest.TestCase):
    def test_watch_uses_the_touch_down_point(self):
        w = (FW / "watch.c").read_text()
        t = body((FW / "ui_sheet_pull.c").read_text(), "static void tick(lv_timer_t *t)")
        self.assertIn("if (!ui_fps_down_point(&s_p0)) s_p0 = p;", t)
        self.assertIn("ui_drag_begin(&s_g, s_p0.y);", t)

    def test_sheets_use_the_quarter_rule(self):
        n = (FW / "nav.c").read_text()
        self.assertIn("ui_drag_settle_open(s_base * SHEET_D, s_v[which] * SHEET_D, toward_open, SHEET_D)", n)
        self.assertIn("ui_drag_settle_open(0, s_v[s_music_sheet] * SHEET_D, toward, SHEET_D)", n)
        self.assertNotIn("ui_drag_past_half(s_v[", n)

    def test_other_callers_unchanged(self):
        # pages and cards keep their own rules: Music's volume page, the alerts card swipe,
        # Pals paging, the drawer's notes pages, Messages' swipe-away
        m = (FW / "music.c").read_text()
        w = (FW / "watch.c").read_text()
        n = (FW / "nav.c").read_text()
        self.assertIn("vp_show(!ui_drag_past_half(s_vp_x, v, PAGE_W), v);", m)
        self.assertIn("int go = ui_drag_release(&s_cd.g, p.x, CARD_W, 12);", w)
        self.assertIn("2.0f * 466 / s_on->frac), v);", (FW / "ui_sheet_pull.c").read_text())   # Alerts, the camera player, Watching
        self.assertIn("s_pal_go = -ui_drag_release(&g, p.x, PAL_PAGE, PAL_TAP);", n)
        self.assertIn("int go_dir = ui_drag_release(&g, p.y, 466, 0);", n)

    def test_built(self):
        self.assertIn('"drag_logic.c"', (FW / "CMakeLists.txt").read_text())
        self.assertIn('#include "drag_logic.h"', (FW / "ui_drag.c").read_text())


class RubberBand(unittest.TestCase):
    """Owner, 16 Dec 8:25 PM ('quick and rubbery'), card 9:08 PM: half speed past the end, stiffening;
    back most of the way in ~120 ms, then eased."""
    @classmethod
    def setUpClass(cls):
        import ctypes, subprocess, tempfile
        so = pathlib.Path(tempfile.mkdtemp()) / "dl.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "drag_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        for f in ("drag_rubber", "drag_rubber_raw", "drag_rubber_back"):
            getattr(cls.lib, f).restype = ctypes.c_float
            getattr(cls.lib, f).argtypes = [ctypes.c_float]

    def test_half_speed_then_stiffer(self):
        r = self.lib.drag_rubber
        self.assertAlmostEqual(r(10.0) / 10.0, 0.53, delta=0.03)   # about half the finger's way at first
        self.assertLess(r(200.0) - r(150.0), r(50.0) - r(0.0))      # stiffer further out
        self.assertLess(r(5000.0), 120.0)                           # never past d
        for x in (5.0, 40.0, 150.0):
            self.assertAlmostEqual(self.lib.drag_rubber_raw(r(x)), x, delta=0.5)

    def test_back_fast_then_slow(self):
        b = self.lib.drag_rubber_back
        self.assertGreater(b(120 / 370), 0.78)   # most of the way by 120 ms
        self.assertLess(b(120 / 370), 0.85)
        self.assertAlmostEqual(b(1.0), 1.0, delta=1e-6)
        self.assertEqual(b(0.0), 0.0)

    def test_every_list_uses_it(self):
        self.assertIn("#define DRAG_RUBBER_BACK_MS 370", (FW / "drag_logic.h").read_text())
        u = (FW / "ui_drag.c").read_text()
        self.assertIn("lv_anim_set_duration(a, DRAG_RUBBER_BACK_MS);", u)
        self.assertIn("lv_anim_set_path_cb(a, rb_back_path);", u)
        for f, name in (("nav.c", "s_chat_list"), ("nav.c", "s_set_scroll"), ("watch.c", "s_list"), ("haptic_lab.c", "s_scroll")):
            src = (FW / f).read_text()
            self.assertTrue(f"ui_scroll_rubber({name});" in src or f"ui_page_follow({name});" in src or f"ui_page_follow_back({name}," in src, f)   # ui_page_follow includes it


class SheetPull(unittest.TestCase):
    """Owner, 16 Dec 10:04 PM: pulling the chat down is fast to respond, then a little stickier;
    the settle is quick then slow, with no long glide."""
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "dl2.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "drag_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.drag_sheet_follow.restype = ctypes.c_float
        cls.lib.drag_sheet_follow.argtypes = [ctypes.c_float, ctypes.c_float]

    def f(self, x):
        return self.lib.drag_sheet_follow(x, 466.0)

    def slope(self, x, h=0.5):
        return (self.f(x + h) - self.f(x - h)) / (2 * h)

    def test_curve(self):
        self.assertAlmostEqual(self.slope(30), 1.0, places=2)      # 1:1 at first
        self.assertAlmostEqual(self.slope(100), 1.0, places=2)
        self.assertAlmostEqual(self.slope(250), 0.6, places=2)     # stickier past ~30 %
        xs = [i * 0.5 for i in range(1, 1200)]
        for a, b in zip(xs, xs[1:]):                               # continuous, no kink
            self.assertLess(abs(self.slope(b) - self.slope(a)), 0.01)
        self.assertGreaterEqual(self.f(0.25 * 466), 0.25 * 466 - 0.01)   # a quarter still opens it

    def test_settle(self):
        import math
        h = (FW / "drag_logic.h").read_text()
        r = float(re.search(r"#define DRAG_SHEET_RESPONSE\s+([0-9.]+)f", h).group(1))
        z = float(re.search(r"#define DRAG_SHEET_DAMPING\s+([0-9.]+)f", h).group(1))
        self.assertEqual(z, 1.0)                                   # no overshoot, no ringing
        w = 2 * math.pi / r
        x = lambda t: 1 - (1 + w * t) * math.exp(-w * t)         # critically damped, from rest
        t30 = next(t / 1000 for t in range(1, 1000) if x(t / 1000) >= 0.3)
        t95 = next(t / 1000 for t in range(1, 1000) if x(t / 1000) >= 0.95)
        self.assertLess(t30, 0.07)                                 # fast first
        self.assertLess(t95, 0.30)                                 # done well inside the old ~0.4 s
        self.assertGreater(t95, 4 * t30)                           # then slower
        n = (FW / "nav.c").read_text()
        self.assertIn("DRAG_SHEET_RESPONSE, DRAG_SHEET_DAMPING);", n)
        self.assertIn("if (v_open > DRAG_SHEET_VMAX) v_open = DRAG_SHEET_VMAX;", n)
        self.assertIn("drag_sheet_follow(-dy, SHEET_D)", n)   # 20 Dec: both sheets rise from the bottom


class TapNotDrag(unittest.TestCase):
    """16 Dec 10:25 PM review of the tap Click everywhere: LVGL sends CLICKED after a hand-made drag
    (a chat pull from the alerts badge, a pal swipe, a card swipe, a volume drag), so the Click checks
    the finger's travel; one Click per answer pill (its own, through haptic_tap_ok)."""
    @classmethod
    def setUpClass(cls):
        import ctypes, subprocess, tempfile
        so = pathlib.Path(tempfile.mkdtemp()) / "dl.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "drag_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.drag_is_tap.restype = ctypes.c_bool
        cls.lib.drag_is_tap.argtypes = [ctypes.c_int, ctypes.c_int]

    def test_slop(self):
        t = self.lib.drag_is_tap
        self.assertTrue(t(0, 0))
        self.assertTrue(t(9, -9))      # a tap's wobble
        self.assertFalse(t(0, 40))     # a chat pull
        self.assertFalse(t(-120, 5))   # a pal swipe
        self.assertFalse(t(15, 0))

    def test_click_checks_travel_first(self):
        m = (FW / "ui_micro.c").read_text()
        i = m.index("void ui_micro_tap(void)")
        tap = m[i:m.index("\n}\n", i)]
        self.assertLess(tap.index("if (tap_was_drag()) return;"), tap.index("tap_now();"))   # the release path; tap_now checks haptic_tap_ok
        self.assertIn("haptic_tap_ok(", m[m.index("static bool tap_now(void)   // false: the gate said no\n{"):])
        self.assertIn("lv_indev_add_event_cb(in, tap_down_cb, LV_EVENT_PRESSED, NULL);", m)
        self.assertIn("return !drag_is_tap(p.x - s_down.x, p.y - s_down.y);", m)

    def test_answer_pill_clicks_once(self):
        n = (FW / "nav.c").read_text()
        i = n.index("static void chat_pill(lv_obj_t *row,")
        self.assertIn("ui_press_own_haptic(b);", n[i:n.index("\n}\n", i)])   # the indev hook skips it
        m = (FW / "ui_micro.c").read_text()
        self.assertIn("if (lv_obj_has_flag(o, UI_PRESS_OWN_HAPTIC)) return;", m)
        j = m.index("void ui_micro_answer_play(")
        self.assertIn("ui_micro_tap();", m[j:m.index("\n}\n", j)])   # its one Click, through haptic_tap_ok

    def test_settings_rows_click(self):
        """The touch-wide hook skips anything 440 px or wider, so full-width Settings rows Click through
        ui_press_click (no squish); the Chime and Voice rows stay quiet: they preview a sound."""
        n = (FW / "nav.c").read_text()
        i = n.index("static lv_obj_t *m_link(")
        self.assertIn("ui_press_click(r);", n[i:n.index("\n}\n", i)])
        self.assertIn("lv_obj_add_event_cb(r, wake_row_cb, LV_EVENT_CLICKED, NULL);\n    ui_press_click(r);", n)
        self.assertNotIn("ui_press_click", n[n.index("chime_row_cb, LV_EVENT_CLICKED"):][:80])
        self.assertIn("void ui_press_click(lv_obj_t *o) { lv_obj_add_event_cb(o, press_cb, LV_EVENT_CLICKED | LV_EVENT_PREPROCESS, NULL); }",
                      (FW / "ui_press.c").read_text())
