"""Pals picker fits under the status bar (owner photo, 19 Dec 7:27 AM: the status bar cut the top off
the pal's name; "make the pals ... 10% smaller so there's more room"). The name starts below the
status bar's bottom edge, the pal sits under the name, and the dots, "Current pal" and the grabber
stay inside the round glass."""
import math, re, unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"


def define(text, name):
    return int(re.search(rf"#define {name}\s+(\d+)", text).group(1))


def line_height(font):
    return int(re.search(r"\.line_height = (\d+)", (M / f"{font}.c").read_text()).group(1))


def inside_circle(x0, x1, y):   # the 466 px round glass
    r = 233
    half = math.sqrt(max(0, r * r - (y - r) ** 2))
    return x0 >= r - half and x1 <= r + half


class PalsFit(unittest.TestCase):
    def setUp(self):
        self.pl = (M / "pals_logic.h").read_text()
        self.nav = (M / "nav.c").read_text()
        self.status_bottom = define((M / "ui_status.h").read_text(), "UI_STATUS_BOTTOM")

    def test_status_bar_bottom_matches_the_strip(self):
        st = (M / "ui_status.c").read_text()
        self.assertEqual(define(st, "STRIP_Y") + define(st, "STRIP_H"), self.status_bottom)

    def test_name_below_the_status_bar(self):
        self.assertIn("at(s_pal_title, 233, PAL_TITLE_Y);", self.nav)
        self.assertIn('s_pal_title = label(s_pals, &inter_bold_28, A_INK, "");', self.nav)
        top = define(self.pl, "PAL_TITLE_Y") - line_height("inter_bold_28") / 2
        self.assertGreaterEqual(top, self.status_bottom + 4)

    def test_pals_ten_percent_smaller_and_under_the_name(self):
        big, y = define(self.pl, "PAL_BIG"), define(self.pl, "PAL_Y")
        self.assertEqual(big, 270)   # 300 x 0.9
        name_bottom = define(self.pl, "PAL_TITLE_Y") + line_height("inter_bold_28") / 2
        self.assertGreaterEqual(y - big / 2, name_bottom)        # the picture starts under the name
        self.assertLess(y + big / 2, define(self.nav, "PAL_DOTS_Y") - 4)   # and ends above the dots

    def test_current_pal_dots_and_grabber_inside_the_glass(self):
        hint_y = define(self.nav, "PAL_HINT_Y")
        h = line_height("inter_semibold_20")
        w = 120   # "Current pal" / "Tap to pick" in SemiBold 20, generous
        self.assertTrue(inside_circle(233 - w / 2, 233 + w / 2, hint_y + h / 2))   # its bottom corners
        self.assertTrue(inside_circle(233 - 45, 233 + 45, 460))                    # the 90 px grabber
        dots_y = define(self.nav, "PAL_DOTS_Y")
        self.assertTrue(inside_circle(233 - 80, 233 + 80, dots_y + 5))

    def test_no_per_frame_scaling(self):
        # the 300 px preview.bin is shrunk once to PAL_BIG and saved; slots draw pre-made sizes 1:1
        self.assertIn("if (pv && *side != PAL_BIG) {", self.nav)
        self.assertIn("sprites_save_preview(dir, pv, PAL_BIG)", self.nav)


if __name__ == "__main__":
    unittest.main()
