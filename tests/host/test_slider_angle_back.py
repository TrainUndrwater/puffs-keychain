"""Owner, 17 Dec 4:09 PM: (1) every slider decides by the first 10 px: within ±35° of sideways it takes
the drag and keeps it till lift; steeper, the page scrolls. (2) "< Title" is one big back button with
a light pill while pressed, on every page. (3) The brightness drag sends the panel at most one level per frame."""
import ctypes
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda f: (FW / f).read_text()


class SlideAngle(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp()
        so = os.path.join(cls.tmp, "dl.so")
        subprocess.check_call(["cc", "-shared", "-fPIC", "-O1", "-o", so, str(FW / "drag_logic.c"), "-I", str(FW), "-lm"])
        cls.lib = ctypes.CDLL(so)

    def d(self, dx, dy):
        return self.lib.drag_slide_decide(dx, dy)

    def test_angles(self):
        self.assertEqual(self.d(5, 3), 0)          # too soon: nothing moves
        self.assertEqual(self.d(12, 0), 1)         # sideways
        self.assertEqual(self.d(-12, 8), 1)        # 33.7°: the slider's
        self.assertEqual(self.d(12, 9), -1)        # 36.9°: the page's
        self.assertEqual(self.d(0, -12), -1)       # straight up

    def test_every_slider_uses_it_and_locks(self):
        nav, lab, ml = rd("nav.c"), rd("haptic_lab.c"), rd("music_logic.c")
        self.assertIn("mode = drag_slide_decide(p.x - p0.x, p.y - p0.y);", nav)
        self.assertIn("if (s_set_scroll) lv_obj_remove_flag(s_set_scroll, LV_OBJ_FLAG_SCROLLABLE);   // the finger drives the slider now", nav)
        self.assertIn("int d = drag_slide_decide(p.x - p0.x, p.y - p0.y);", lab)
        self.assertIn("lv_obj_remove_flag(s_scroll, LV_OBJ_FLAG_SCROLLABLE);   // the finger drives the slider now", lab)
        self.assertIn("on_row ? (dy < 0 ? -dy : dy) * 1000 > (dx < 0 ? -dx : dx) * 1192", ml)   # Sonos volume: +-50 deg (27 Dec)


class BackButton(unittest.TestCase):
    def test_shared_and_used(self):
        p = rd("ui_press.c")
        b = p[p.index("lv_obj_t *ui_back_button("):]
        b = b[:b.index("\n}\n")]
        for part in ("lv_obj_set_size(b, LV_SIZE_CONTENT, UI_BACK_H);", "lv_obj_set_ext_click_area(b, 16);", "ui_press_add_halo(b);"):
            self.assertIn(part, b)
        self.assertIn("#define UI_BACK_H 64", rd("ui_press.h"))
        self.assertIn("if (w * 4 > h * 5) { hw = w + 8; hh = h; }", p)   # a pill, not a huge circle
        for f in ("nav.c", "haptic_lab.c", "watch.c"):
            self.assertIn("ui_back_button(h, &inter_bold_28", rd(f))
            self.assertNotIn("LV_SYMBOL_LEFT", rd(f))


class BrightnessOncePerFrame(unittest.TestCase):
    def test(self):
        nav = rd("nav.c")
        a = nav[nav.index("static void bright_apply(int pct, bool done)"):]
        a = a[:a.index("\n}\n")]
        self.assertIn("if (!done) { s_bright_want = pct; return; }", a)
        self.assertIn("LV_EVENT_REFR_READY", a)
        f = nav[nav.index("static void bright_frame_cb(lv_event_t *e)"):]
        self.assertIn("if (want < 0 || want == s_bright_sent) return;", f[:400])


if __name__ == "__main__":
    unittest.main()
