"""live_tools.c's one waiting ask holds every tool's words: mail's longest name in a, the longest list of rooms in b.
A merge that keeps the shorter of two sizes fails here (29 Dec: mail made a longer, music made b longer)."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


def read(f): return (FW / f).read_text()


class AskSizes(unittest.TestCase):
    def test_the_words_fit(self):
        c = read("live_tools.c")
        size = {k: int(v) for k, v in re.findall(r"\b([abc])\[(\d+)\]", re.search(r"typedef struct \{(.*?)\} ask_t;", c, re.S)[1])}
        names = re.findall(r'\\"name\\":\\"(\w+)', read("mailcal_logic.h"))
        self.assertIn("email_picture", names)
        self.assertGreater(size["a"], max(map(len, names)))
        rooms = int(re.search(r"#define FIND_ROOM_MAX\s+(\d+)", read("sonos_find.h"))[1])
        self.assertGreaterEqual(size["b"], rooms)
        self.assertGreaterEqual(int(re.search(r"b\[(\d+)\]", re.search(r"typedef struct \{[^}]*\} lt_route_t;", read("live_tools_logic.h"))[0])[1]), rooms)
        self.assertIn("room[FIND_ROOM_MAX]", re.search(r"static struct \{[^}]*\} s_voice;", read("music.c"))[0])


if __name__ == "__main__":
    unittest.main()
