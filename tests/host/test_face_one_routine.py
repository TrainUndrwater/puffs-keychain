"""Moss chosen, home stayed without it; Fox chosen, Moss flashed first. The rule: one
routine for every face, load it, then draw it, and keep it on screen. Source checks that the routine is in the build:
a chosen face's first frame is shown on home and on every mirror (the UI v2 home face) even under a hold, the old
picture stays until then, and three log lines say what happened."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i)]


class FaceOneRoutine(unittest.TestCase):
    def setUp(self):
        self.s = (FW / "sprites.c").read_text()

    def test_choosing_a_face_asks_for_its_first_frame(self):
        b = body(self.s, "static bool set_pal(const char *pal, bool save, const sprite_hdr_t *known)")
        self.assertLess(b.index("s_reopen = true;"), b.index("s_face_new = true;"))
        self.assertIn('use_log("pal: %s %s (hold', b)
        self.assertIn('save ? "chosen" : "shown, not saved"', b)
        self.assertLess(b.index("s_face_new = true;"), b.index("pal_save();"))   # the refusal above returns first

    def test_a_hold_never_skips_the_first_frame(self):
        self.assertIn("!s_rebuilt_show && !s_face_new && !face_pending) {", self.s)
        self.assertIn('use_log("pal: %s not shown 3 s after it was chosen', self.s)

    def test_the_opening_marks_it_and_the_draw_shows_it_everywhere(self):
        self.assertIn("if (s_face_new) face_pending = true;", self.s)
        b = body(self.s, "static void show_slot(int slot, bool all)")
        self.assertIn("&& !all;", b)                                   # never a part redraw: the whole picture
        self.assertRegex(b, r"if \(s_mirror\[m\] && \(all \|\| lv_obj_is_visible")
        self.assertIn("if (all) lv_obj_invalidate(s_mirror[m]);", b)
        self.assertIn("bool first = face_pending;\n        show_slot(slot, first);", self.s)
        self.assertIn('use_log("pal: %s first frame shown', self.s)
        self.assertEqual(len(re.findall(r"show_slot\([^)]*\);", self.s)), 3)   # the player, a quick ask's pose, and the kept picture as a lend ends (31 Dec)

    def test_old_picture_stays_until_the_swap(self):
        # nothing clears home's picture on a same-size choice: the old frame stays until the new one is drawn
        b = body(self.s, "static bool set_pal(const char *pal, bool save, const sprite_hdr_t *known)")
        self.assertNotIn("lv_image_set_src", b)
        self.assertNotIn("memset(s_buf", b)


if __name__ == "__main__":
    unittest.main()
