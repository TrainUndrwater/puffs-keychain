"""A chat scroll's end redraws the bottom strip only, not the whole screen (22 Dec: every glide ended on one long frame)."""
import unittest
from pathlib import Path

NAV = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()


class ScrollEnd(unittest.TestCase):
    def test_bottom_strip_only(self):
        cb = NAV[NAV.index("static void chat_scroll_cb(lv_event_t *e)\n{"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn("lv_area_t strip = { 0, 466 - CHAT_END_STRIP, 465, 465 };", cb)
        self.assertIn("lv_obj_invalidate_area(lv_screen_active(), &strip);", cb)
        self.assertNotIn("lv_obj_invalidate(lv_screen_active());", cb)
        self.assertIn("#define CHAT_END_STRIP (2 * CONFIG_PUFFS_LCD_BUF_LINES)", NAV)   # two draw strips


if __name__ == "__main__":
    unittest.main()
