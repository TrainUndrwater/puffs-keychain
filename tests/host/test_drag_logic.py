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
        cls.lib.watch_swipe_ours.argtypes = [ctypes.c_bool, ctypes.c_int, ctypes.c_int]
        cls.lib.watch_swipe_ours.restype = ctypes.c_bool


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
    def test_bottom_zone_no_longer_steals_a_scroll(self):
        ours = self.lib.watch_swipe_ours
        for y in (300, 360, 380, 399):
            self.assertFalse(ours(True, 300, y), y)   # the list can still scroll: it's the list's
        self.assertTrue(ours(True, 300, 400))         # the home bar's strip
        self.assertTrue(ours(True, 300, 465))

    def test_at_the_end_the_swipe_takes_over_anywhere(self):
        for y in (40, 200, 380):
            self.assertTrue(self.lib.watch_swipe_ours(True, 2, y))
            self.assertTrue(self.lib.watch_swipe_ours(True, 0, y))
        self.assertFalse(self.lib.watch_swipe_ours(True, 3, 200))

    def test_strip_matches_the_home_bar(self):
        w = (FW / "watch.c").read_text()
        self.assertIn("lv_obj_set_pos(s_list_strip, 0, 400);", w)
        self.assertIn("#define DRAG_HOME_STRIP_Y 400", (FW / "drag_logic.h").read_text())


class Wiring(unittest.TestCase):
    def test_watch_uses_the_touch_down_point(self):
        w = (FW / "watch.c").read_text()
        b = body(w, "static void swipe_tick(void)")
        self.assertIn("lv_indev_add_event_cb(in, touch_down_cb, LV_EVENT_PRESSED, NULL)", b)
        self.assertIn("p0 = hooked ? s_touch_p0 : p;", b)
        self.assertIn("ui_drag_begin(&g, p0.y);", b)
        self.assertIn("watch_swipe_ours(s_view == W_LIST, lv_obj_get_scroll_bottom(s_list), p0.y)", b)
        self.assertNotIn("p.y >= 360", b)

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
        self.assertIn("bool gone = ui_drag_past_half(-s_sw_y, -v, 466);", w)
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
            self.assertIn(f"ui_scroll_rubber({name});", (FW / f).read_text(), f)
