"""28 Dec (boot-lean 5): the Faces screen (row, slots, live square, tick, 24 dots) is made at its first open, and the
Watch face's objects only when Watch is the home choice (at boot if saved so, else at the tick after it's picked)."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()
HW = (FW / "home_watch.c").read_text()


def func(text, head):
    i = re.search(re.escape(head) + r"[^\n;]*\n\{", text).start()
    return text[i:text.index("\n}\n", i)]


class FacesAtFirstOpen(unittest.TestCase):
    def test_not_at_boot(self):
        self.assertNotIn("build_pals();", func(NAV, "void nav_init(lv_obj_t *home)"))

    def test_open_builds_before_use(self):
        op = func(NAV, "static void open_pals(void)")
        self.assertLess(op.index("if (!s_pals) {"), op.index("build_pals();"))
        self.assertLess(op.index("build_pals();"), op.index("pals_show();"))
        self.assertLess(op.index("build_pals();"), op.index("go(s_pals"))
        self.assertIn("if (s_light) theme_apply(s_pals);", op)
        self.assertIn('"faces: built at the first open in %d ms"', op)
        self.assertEqual(NAV.count("build_pals();"), 1)

    def test_outside_users_guarded(self):
        self.assertIn("if (!s_pals || !s_pal_row) return false;", NAV)
        self.assertIn("if (s_pals && lv_obj_is_visible(s_pals)) pal_slots_refresh();", NAV)
        self.assertIn("if (!s_pal_live_on) return;", func(NAV, "static void pal_live_stop(void)"))
        self.assertIn("if (!s_pals_open) return;", func(NAV, "static void pals_closed(void)"))
        self.assertIn("if (s_pal_img[k]) lv_image_set_src(s_pal_img[k], NULL);", NAV)   # theme change


class WatchFaceOnlyForWatch(unittest.TestCase):
    def test_init_builds_only_for_watch(self):
        init = func(HW, "void home_watch_init(void)")
        self.assertIn("s_home_scr = lv_screen_active();", init)
        self.assertIn("if (s_on) face_build();", init)
        self.assertNotIn("mk(", init)
        b = func(HW, "static void face_build(void)")
        self.assertIn("if (s_face || !s_home_scr) return;", b)
        self.assertIn("lv_display_add_event_cb(lv_display_get_default(), inv_cb", b)   # its hooks only with it

    def test_tick_builds_after_pick(self):
        t = func(HW, "void home_watch_tick(bool pal_busy)")
        self.assertIn("if (!s_face && !s_on) return;", t)
        self.assertLess(t.index("bsp_display_lock(-1);"), t.index("face_build();"))
        self.assertIn("if (!s_face) { bsp_display_unlock(); return; }", t)

    def test_release_guarded(self):
        self.assertIn("if (s_on && s_face) { layout(0, 0); premake_soon(); }", func(HW, "void home_watch_release(bool on)"))


if __name__ == "__main__":
    unittest.main()
