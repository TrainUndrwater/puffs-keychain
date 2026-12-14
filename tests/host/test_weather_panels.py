"""iOS redesign 06 (owner approved 12 Dec, 10:12 PM): the weather card in chat keeps its full
width, 80 px temperature, hourly five at a time and five day rows of 48 px; hourly and daily sit
in two darker inset panels (black at 18%) instead of divider lines, sentence-case captions with a
small icon, a brighter sky, lows dimmed and highs white, hairlines between days."""
import unittest
from pathlib import Path

W = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "weather_card.c").read_text()


class WeatherPanels(unittest.TestCase):
    def test_panels_not_dividers(self):
        self.assertNotIn("divider(card)", W)
        self.assertIn("if (cJSON_GetArraySize(hours) > 0) hourly(panel(card), hours);", W)
        self.assertIn("if (cJSON_GetArraySize(days) > 0) daily(panel(card), days);", W)
        p = W[W.index("static lv_obj_t *panel(lv_obj_t *card)"):][:700]
        self.assertIn("lv_obj_set_style_bg_opa(p, 46, 0);", p)   # 18% black
        self.assertEqual(round(0.18 * 255), 46)

    def test_sentence_case_captions(self):
        self.assertIn('heading(col, "Hourly", true);', W)
        self.assertIn('heading(col, n == 5 ? "Next 5 days" : "Next days", false);', W)
        self.assertNotIn('"HOURLY"', W)

    def test_sky_and_temps(self):
        self.assertIn("#define C_TOP       0x3F7BC8", W)
        self.assertIn("#define C_BOTTOM    0x274C86", W)
        self.assertIn("l = text(row, &inter_regular_22, C_LOW, v);", W)       # lows dimmed
        self.assertIn("l = text(row, &inter_semibold_22, C_INK, v);", W)      # highs white

    def test_kept(self):
        self.assertIn("#define CARD_W      466", W)
        self.assertIn("#define HOURS_PAGE  5", W)
        self.assertIn("lv_obj_set_size(row, INNER_W, 48);", W)
        self.assertIn("inter_regular_80_num", W)


if __name__ == "__main__":
    unittest.main()
