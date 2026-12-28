"""The drawer on the same purple gradient as Messages and Alerts (owner, 22 Dec 5:56 PM): one set of bands in PSRAM
(ui_backdrop), shown by three views; no copy per screen; opaque (a cover, no blend)."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()
WATCH = (FW / "watch.c").read_text()


class OneBackdrop(unittest.TestCase):
    def test_three_views_one_buffer(self):
        self.assertIn("s_apps_bg = ui_backdrop_create(nav_chat_bands(), s_apps, 466);", NAV)
        self.assertIn("s_chat_bg = ui_backdrop_create(&s_chat_bd, chat, 466);", NAV)
        self.assertIn("s_stack_bg = ui_backdrop_create(nav_chat_bands(), lv_layer_top(), 466);", WATCH)
        self.assertIn("ui_backdrop_t *nav_chat_bands(void) { return &s_chat_bd; }", NAV)
        # PSRAM counted once: one ui_backdrop_t holds tiles in the whole firmware (Music's own aside)
        decl = [f.name for f in FW.glob("*.c") for _ in re.finditer(r"static ui_backdrop_t s_\w+;", f.read_text())]
        self.assertEqual(sorted(decl), ["music.c", "nav.c"])

    def test_shown_in_dark_mode_when_made(self):
        i = NAV.index("static void apps_backdrop_sync(void)")
        sync = NAV[i:NAV.index("\n}\n", i)]
        self.assertIn("bool on = !s_light && nav_chat_bands_take();", sync)   # taken if freed while shut (27 Dec)
        self.assertIn("apps_backdrop_sync();", NAV[NAV.index("static void apply_sheet(int which, float v)"):])

    def test_names_readable(self):
        i = NAV.index("static lv_obj_t *drawer_label(")   # every tile's name (icon_tile calls it)
        self.assertIn("ui_backdrop_text_shadow(l);", NAV[i:NAV.index("\n}\n", i)])

    def test_opaque(self):
        bd = (FW / "ui_backdrop.c").read_text()
        self.assertIn("info->res = LV_COVER_RES_COVER;", bd)


if __name__ == "__main__":
    unittest.main()
