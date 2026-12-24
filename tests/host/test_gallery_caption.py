"""Owner 22 Dec 10:28 PM: "See how the caption is being cut off, there's a height restriction". The Gallery caption
sizes to its words: the prompt in up to 2 lines (then "..."), the time on its own line, the box inside the round glass."""
import math
import re
import unittest
from pathlib import Path

G = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "gallery.c").read_text()


def num(name):
    return int(re.search(r"#define " + name + r"\s+(\d+)", G).group(1))


class Caption(unittest.TestCase):
    def test_no_fixed_height(self):
        self.assertIn("lv_obj_set_size(s_pill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);", G)
        self.assertNotIn("lv_obj_set_size(s_pill, LV_SIZE_CONTENT, 44);", G)

    def test_two_lines_then_dots_and_time_apart(self):
        self.assertIn("LV_LABEL_LONG_DOT", G)
        self.assertIn("2 * lv_font_get_line_height(&inter_regular_22)", G)
        self.assertIn("lv_label_set_text(s_ptime, when);", G)
        self.assertNotIn('" \\xC2\\xB7 "', G)   # the time isn't on the prompt's line any more

    def test_inside_the_round_glass_for_a_long_prompt(self):
        w = num("CAP_TEXT_W") + 2 * num("CAP_PAD_X")
        line22, line16 = 27, 20                       # Inter 22 and 16 line heights (about)
        h = 2 * num("CAP_PAD_Y") + 2 * line22 + 2 + line16
        bottom = 466 - num("CAP_BOTTOM")
        for y in (bottom, bottom - h):                # both of its corners' rows
            half = math.sqrt(233 ** 2 - (y - 233) ** 2)
            self.assertLessEqual(w / 2 + 6, half, y)  # (6 px for its rounded corners)


if __name__ == "__main__":
    unittest.main()
