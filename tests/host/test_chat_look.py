"""iOS redesign 03 and 05 (owner approved 12 Dec, 10:12 PM): the shared chat keeps its structure
(solid blue and white bubbles, tails, the x 40..426 column, the pal at 50% behind); the timestamp
drops to 16 px grey, the typing bubble's dots grow to the mockup's 11 px, soft black fades sit at
the top and bottom edges (static, no blur), and the grabber becomes the slim home bar."""
import unittest
from pathlib import Path

NAV = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()


def body(start, n=4200):
    return NAV[NAV.index(start):][:n]


class ChatLook(unittest.TestCase):
    def test_timestamp_16(self):
        self.assertIn("#define CHAT_FONT_STAMP (&inter_semibold_16)", NAV)
        self.assertIn("label(row, CHAT_FONT_STAMP, CHAT_C_TIME, t);", body("static void maybe_timestamp(void)", 1200))
        self.assertIn("label(row, CHAT_FONT_STAMP, s_light ? 0x8E8E93 : CHAT_C_TIME, st);", NAV)   # restored ones too
        self.assertIn("#define CHAT_FONT_TIME  (&inter_semibold_20)", NAV)                          # notes keep theirs

    def test_fades_static(self):
        b = body("static void build_chat(void)\n{", 6000)
        self.assertIn("s_chat_fade[0] = box(chat, 466, CHAT_FADE_H, 0, CHAT_C_BG);", b)
        self.assertIn("s_chat_fade[1] = box(chat, 466, CHAT_BFADE_H, 0, CHAT_C_BG);", b)
        self.assertNotIn("lv_obj_add_flag(fade, LV_OBJ_FLAG_HIDDEN);", b)
        # children of the sheet, not of the scrolling list: they don't scroll
        self.assertNotIn("box(s_chat_list, 466, CHAT_FADE_H", NAV)

    def test_home_bar(self):
        b = body("static void build_chat(void)\n{", 6000)
        self.assertIn("s_chat_homebar = box(chat, 96, 5, 3, CHAT_C_GRABBER);", b)
        self.assertIn("lv_obj_set_pos(grab, 185, 447);", b)
        self.assertIn("lv_obj_set_pos(zone, 0, CHAT_GRAB_Y);", b)   # the swipe zone is where it was

    def test_typing_dots(self):
        self.assertIn("const int d = 11, gap = 7;", body("static lv_obj_t *typing_dots_c(lv_obj_t *bub, uint32_t color, bool inset)\n{", 600))

    def test_bubbles_breathe(self):
        """03: 1 px more line height and 2 px more side padding."""
        self.assertIn("#define CHAT_PAD_H      18", NAV)
        self.assertIn("#define CHAT_LINE_GAP   1", NAV)

    def test_structure_kept(self):
        self.assertIn("#define CHAT_COL_X      40", NAV)
        self.assertIn("#define CHAT_COL_W      386", NAV)
        self.assertIn("#define CHAT_C_YOU      0x0A84FF", NAV)


if __name__ == "__main__":
    unittest.main()
