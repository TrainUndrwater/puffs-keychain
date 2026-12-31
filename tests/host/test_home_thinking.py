"""Home while Puffs thinks and answers: the thinking dots by the head, and the answer in the chat's own white bubble on
Puffs' side of the column. The typing bubble and your own words on home had no caller left (30 Dec) and are gone."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
A = (FW / "avatar.c").read_text()


def body(start):
    i = A.index(start)
    return A[i:A.index("\n}\n", i)]


class HomeThinking(unittest.TestCase):
    def test_nothing_makes_what_nothing_shows(self):
        for f in FW.glob("*.[ch]"):
            self.assertIsNone(re.search(r"\b(avatar_talk_wait|avatar_talk_heard|s_talk_bubble|avatar_badge_beside|watch_badge_hit)\b",
                                        f.read_text(errors="replace")), f.name)

    def test_the_answer_on_puffs_side(self):
        b = body("static void build_talk(void)\n{")
        self.assertIn("lv_obj_set_style_bg_color(s_heard, lv_color_white(), 0);", b)
        self.assertIn("lv_obj_set_style_text_color(s_heard, lv_color_black(), 0);", b)
        self.assertEqual(len(re.findall(r"set_style_(?:bg|text)_color\(s_heard,", A)), 2)   # one look, set once
        v = body("static void heard_vis(bool show)\n{")
        self.assertIn("nav_tail(0xFFFFFF, 22, true)", v)
        self.assertIn("lv_obj_align(s_heard, LV_ALIGN_BOTTOM_LEFT, TALK_COL_L, -(466 - TALK_BOTTOM));", v)

    def test_flown_words_dont_come_back(self):
        f = body("void avatar_talk_fly_away(void)\n{")
        self.assertIn("s_say_n = s_say_i = 0;", f)
        self.assertIn("s_say_on = false;", f)

    def test_thinking_dots(self):
        m = A[A.index("case MOOD_THINKING:\n"):]
        self.assertIn("hide(s_bubble[i], false);", m[:m.index("break;")])


if __name__ == "__main__":
    unittest.main()
