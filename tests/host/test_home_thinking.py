"""iOS redesign 22 (owner approved 12 Dec, 10:12 PM): thinking on home uses the chat's own
typing bubble in Puffs' column instead of the cream "One sec..." bubble by the pal's head, and
your words stay in the blue bubble on the right of the column, not centred."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
A = (FW / "avatar.c").read_text()


def body(start, n=2600):
    return A[A.index(start):][:n]


class HomeThinking(unittest.TestCase):
    def test_no_cream_bubble(self):
        self.assertNotIn("COL_CREAM", A)
        self.assertNotIn("lv_label_set_text(l, \"One sec", A)

    def test_typing_bubble_in_puffs_place(self):
        b = body("static void build_talk(void)\n{")
        self.assertIn("lv_obj_set_style_bg_color(s_talk_bubble, lv_color_hex(COL_PUFFS), 0);", b)
        self.assertIn("lv_obj_align(s_talk_bubble, LV_ALIGN_TOP_LEFT, TALK_COL_L, TALK_BOTTOM - (TALK_DOT + 38));", b)
        self.assertIn("nav_tail(COL_PUFFS, 25, true)", b)           # the chat's tail, toward the pal
        self.assertIn("#define TALK_COL_L    40", A)                # the chat's column, x 40..426
        self.assertIn("#define TALK_COL_R    426", A)

    def test_your_words_on_the_right(self):
        v = body("static void heard_vis(bool show)\n{", 1600)
        self.assertIn("LV_ALIGN_BOTTOM_RIGHT, -(466 - TALK_COL_R)", v)
        self.assertNotIn("LV_ALIGN_BOTTOM_MID", v)
        self.assertIn("TALK_BOTTOM - (TALK_DOT + 38) - TALK_GAP", v)   # above the typing bubble

    def test_dots_only_while_shown(self):
        self.assertIn("talk_dots(true);", body("void avatar_talk_wait(const char *heard)\n{", 900))
        self.assertIn("talk_dots(false);", body("void avatar_talk_clear(void)\n{", 400))


if __name__ == "__main__":
    unittest.main()
