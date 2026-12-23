"""Glance weather card (owner picked it 19 Dec 7:57 AM PT): the old card was ~810 px tall
(1.7 screens) and ~165 objects, too big for ui_cache, so it redrew every frame while the chat
scrolled. Glance: "City · condition", big icon + temperature + today's high/low, one opaque
panel with the next 3 days. No hours, paging, captions, bars, gradient or see-through panel."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
W = (ROOT / "firmware" / "main" / "weather_card.c").read_text()
UC = (ROOT / "firmware" / "main" / "ui_cache.c").read_text()
FC = (ROOT / "companion" / "puffs_forecast.py").read_text()


def define(name, src=W):
    return int(re.search(rf"#define {name}\s+(0x[0-9A-Fa-f]+|\d+)", src).group(1), 0)


class WeatherGlance(unittest.TestCase):
    def test_three_days_no_hours(self):
        self.assertEqual(define("DAYS"), 3)
        self.assertNotIn("hourly(", W)
        self.assertNotIn("SCROLL_ONE", W)          # no pager
        self.assertNotIn("Next 5 days", W)
        self.assertNotIn("bg_grad", W)             # no gradient card, no gradient bars
        self.assertIn('"daily": days[:3]', FC)     # the Mac sends only what shows
        self.assertNotIn('"hourly": hours', FC)

    def test_no_panel(self):   # frosted (22 Dec 9:03 AM): the days sit under a thin line on the card's glass
        self.assertNotIn("lv_obj_set_style_bg_opa(p,", W)
        self.assertNotIn("bg_opa(p, 46", W)

    def test_fits_round_glass(self):
        # the outer days must stay inside the circle at the card's bottom
        self.assertLessEqual(define("DAY_W") * 3 + 2 * define("PANEL_PAD_H"), 360)

    def test_cacheable(self):
        # what the card's children cover (panel width x about 226 px) must stay under ui_cache's
        # picture limit, or the card redraws every frame again
        max_px = 466 * 200
        self.assertIn("#define UC_MAX_PX    (466 * 200)", UC)
        panel_w = define("DAY_W") * 3 + 2 * define("PANEL_PAD_H")
        self.assertLess(panel_w * 240, max_px)
        self.assertLessEqual(W.count("plain(") + W.count("text(") + W.count("icon("), 40)

    def test_kept(self):
        self.assertIn("#define CARD_W      MEDIA_BUBBLE_W", W)   # a message bubble now (22 Dec): test_media_bubble
        self.assertIn("inter_regular_80_num", W)
        self.assertIn("text(t, &inter_regular_22, true, v);", W)   # lows dimmed (78%), highs white


if __name__ == "__main__":
    unittest.main()
