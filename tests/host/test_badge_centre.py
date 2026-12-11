"""The orange alert badge on home sits on the screen's vertical centre line
(owner, 11 Dec 8:12, with a photo: it was at x 206, left of centre)."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class BadgeCentreTest(unittest.TestCase):
    def test_badge_on_centre_line(self):
        watch = (ROOT / "firmware/main/watch.c").read_text()
        x = int(re.search(r"#define BADGE_X (\d+)", watch).group(1))
        self.assertLessEqual(abs(x - 466 // 2), 1)
        build = watch[watch.index("static void build_badge"):]
        self.assertIn("at(s_badge, BADGE_X, BADGE_Y);", build[:600])   # at() places by the centre
        self.assertIn("int dx = x - BADGE_X", watch)                     # and the touch target follows it

    def test_battery_left_of_it(self):
        avatar = (ROOT / "firmware/main/avatar.c").read_text()
        beside = avatar[avatar.index("void avatar_badge_beside"):]
        self.assertIn("LV_ALIGN_TOP_RIGHT, -(466 - (left_x - 10))", beside[:700])   # right edge 10 px left of the badge


if __name__ == "__main__":
    unittest.main()
