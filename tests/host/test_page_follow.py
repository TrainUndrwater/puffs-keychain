"""Owner, 17 Dec 4:36-4:37 PM: "pages should also stretch to follow your finger"; "follow finger should
be a standard library for all relevant pages". ui_page_follow (ui_drag.c): the rubber band past the ends,
and a page that fits on the screen (LVGL gives it no elastic) stretches with the finger and springs back."""
import ctypes
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda f: (FW / f).read_text()


class PageFollow(unittest.TestCase):
    def test_library(self):
        d = rd("ui_drag.c")
        f = d[d.index("void ui_page_follow_back(lv_obj_t *page, const ui_back_t *back)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("ui_scroll_rubber(page);", f)
        for ev in ("LV_EVENT_PRESSED", "LV_EVENT_PRESSING", "LV_EVENT_RELEASED", "LV_EVENT_PRESS_LOST"):
            self.assertIn(ev, f)
        c = d[d.index("static void st_cb(lv_event_t *e)"):]
        c = c[:c.index("\n}\n")]
        self.assertIn("s_st_mode = d < 0 && st_fits(o) && !(b && b->no_stretch) ? 1 : -1;", c)   # only up/down, only a page that fits
        self.assertIn("drag_rubber((float)LV_ABS(dy))", c)
        self.assertIn("lv_anim_set_duration(&a, DRAG_RUBBER_BACK_MS);", c)

    def test_pages_use_it(self):
        self.assertIn("ui_page_follow_back(s_set_scroll, &s_m_back);", rd("nav.c"))     # Settings and its pages
        self.assertIn("ui_page_follow_back(s_scroll, &s_hb);", rd("haptic_lab.c"))  # Haptics and its pages

    def test_band_stiffens(self):
        tmp = tempfile.mkdtemp()
        so = os.path.join(tmp, "dl.so")
        subprocess.check_call(["cc", "-shared", "-fPIC", "-O1", "-o", so, str(FW / "drag_logic.c"), "-I", str(FW), "-lm"])
        lib = ctypes.CDLL(so)
        lib.drag_rubber.restype = ctypes.c_float
        lib.drag_rubber.argtypes = [ctypes.c_float]
        a, b = lib.drag_rubber(40.0), lib.drag_rubber(200.0)
        self.assertTrue(0 < a < 40 and a < b < 200 and b - a < 160)



class SwipeBackFollows(unittest.TestCase):
    """Swiping right on a Settings page moves it with the finger, its parent underneath from -30 %."""
    def test_library(self):
        d = rd("ui_drag.c")
        self.assertIn("if (d > 0 && dx > 0) {   // to the right: back", d)
        t = d[d.index("static void bk_tick(lv_timer_t *t)"):]
        t = t[:t.index("\n}\n")]
        self.assertIn("bool back = ui_drag_project(x, v) > BK_W * 35 / 100;", t)
        self.assertIn("gp_spring(&s_bk, bk_apply, back ? bk_gone : bk_home", t)
        self.assertIn("int32_t ux = -BK_PEEK + x * BK_PEEK / BK_W;", d)
        self.assertIn("lv_obj_set_style_translate_x(s_bk_under, ux, 0);", d)
        self.assertIn("lv_indev_reset(in, NULL); lv_indev_wait_release(in);", d)   # no click, no gesture

    def test_settings_uses_it(self):
        n = rd("nav.c")
        self.assertIn("ui_page_follow_back(s_set_scroll, &s_m_back);", n)
        self.assertIn("static const ui_back_t s_m_back = { m_can_back, m_under, m_back_done, m_back_cancel };", n)
        self.assertIn("lv_obj_move_background(s_set_park);", n)



class SwipeBackEverywhere(unittest.TestCase):
    """Haptics and Watching pages swipe back with the finger too (17 Dec), the page it goes back to underneath."""
    def test_haptics(self):
        h = rd("haptic_lab.c")
        self.assertIn("ui_page_follow_back(s_scroll, &s_hb);", h)
        self.assertIn("static const ui_back_t s_hb = { hb_can, hb_under, hb_done, hb_cancel };", h)
        # the pages on the way back stay built (hidden) while a sub-page is open
        self.assertIn("if (k != eff && on_way_back(k, eff) && lv_obj_get_child_count(s_page[k])) {", h)
        self.assertIn("if (lk < 0 || !on_way_back(lk, s_cur)) lv_obj_clean(s_leaving);", h)

    def test_watching(self):
        w = rd("watch.c")
        self.assertIn("ui_page_follow_back(s_list, &s_wb);", w)
        self.assertIn("static const ui_back_t s_wb = { wb_can, wb_under, wb_done, wb_gone, true, true };", w)
        self.assertIn("list_fill_under(s_under_in);", w)

    def test_pages_using_the_library(self):
        """Every full-screen page with a back uses the shared follow-the-finger library."""
        uses = {f: rd(f).count("ui_page_follow_back(") for f in ("nav.c", "haptic_lab.c", "watch.c")}
        self.assertTrue(all(v >= 1 for v in uses.values()), uses)
        d = rd("ui_drag.c")
        self.assertIn("if (s_bk_under && s_bk && s_bk->clear) lv_obj_set_width(s_bk_under, x - ux > 0 ? x - ux : 0);", d)
        self.assertIn("!(b && b->no_stretch)", d)



class TitleRowSwipesBack(unittest.TestCase):
    """A drag that starts on a back button's title follows the finger too; a tap stays a tap."""
    def test_back_button_hands_up(self):
        p = rd("ui_press.c")
        b = p[p.index("lv_obj_t *ui_back_button("):]
        b = b[:b.index("\n}\n")]
        self.assertIn("ui_page_follow_hand_up(b);", b)
        self.assertIn("lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);", b)
        d = rd("ui_drag.c")
        self.assertIn("if (p) lv_obj_send_event(p, lv_event_get_code(e), NULL);", d)
        self.assertIn("for (int i = 0; i < FOLLOW_MAX; i++) if (!s_follow[i]) { s_follow[i] = page; break; }", d)


if __name__ == "__main__":
    unittest.main()
