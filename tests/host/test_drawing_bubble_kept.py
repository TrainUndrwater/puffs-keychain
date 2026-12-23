"""Opening a drawing full screen keeps its bubble's picture when there's room (owner, 22 Dec 9:27 PM: "tapping an image
removes the image and shows a black message bubble ... after a few seconds the image appears")."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
DRAW = (FW / "draw.c").read_text()
NAV = (FW / "nav.c").read_text()


def body(src, head):
    b = src[src.index(head):]
    return b[:b.index("\n}\n")]


class BubbleKept(unittest.TestCase):
    def test_let_go_only_without_room(self):
        f = body(DRAW, "static int full_show(uint32_t seq, bool reveal)")
        first = f.index("uint16_t *px = full_px_now(&side);")
        others = f.index("nav_chat_drawing_drop_others(id);")
        all_ = f.index("nav_chat_drawing_drop_all();")
        self.assertLess(first, others)                         # room as it is: nothing let go
        self.assertLess(others, all_)                          # then the other drawings'
        self.assertIn("if (!px) {\n        nav_chat_drawing_drop_all();", f)   # its own only when nothing else made room
        self.assertNotIn("nav_chat_drawing_drop_all();", f[:first])

    def test_others_spares_this_one(self):
        o = body(NAV, "void nav_chat_drawing_drop_others(const char *id)")
        self.assertIn("strcmp(s_camcards[k].id, id)", o)


if __name__ == "__main__":
    unittest.main()
