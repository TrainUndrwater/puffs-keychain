"""Messages: the space between bubbles is half as much again (owner, 22 Dec 5:34 PM); tails unchanged."""
import re
import unittest
from pathlib import Path

N = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()


def define(name):
    return int(re.search(r"#define %s\s+(\d+)" % name, N).group(1))


class BubbleSpacing(unittest.TestCase):
    def test_half_as_much_again(self):
        self.assertEqual(define("CHAT_BUBBLE_SAME"), round(5 * 1.5 + 0.01))
        self.assertEqual(define("CHAT_BUBBLE_GROUP"), 14 * 3 // 2)
        self.assertEqual(define("CHAT_BUBBLE_CARD"), 22 * 3 // 2)

    def test_regroup_uses_them(self):
        rg = N[N.index("static void regroup(void)"):]
        rg = rg[:rg.index("\n}\n")]
        self.assertIn("prev == k         ? CHAT_BUBBLE_SAME : CHAT_BUBBLE_GROUP;", rg)
        self.assertIn("? CHAT_BUBBLE_CARD", rg)
        self.assertIn("if (next == k) lv_obj_add_flag(tail, LV_OBJ_FLAG_HIDDEN);", rg)   # tails as before


if __name__ == "__main__":
    unittest.main()
