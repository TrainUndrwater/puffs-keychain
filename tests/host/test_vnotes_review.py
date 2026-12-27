"""GF's review of voice notes: a call started from Messages while a note records is not recorded into
the note, and the tilted pal frames' "no room" marker fits its variable."""
import pathlib
import re
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class Review(unittest.TestCase):
    def test_a_call_is_not_in_the_note(self):
        a = (FW / "audio.c").read_text()
        self.assertIn("!atomic_load(&s_ptt_on) && !(note && live_on())", a)

    def test_no_room_marker_fits(self):
        n = (FW / "nav.c").read_text()
        m = re.search(r"\b(u?int(8|16|32)_t|int)\s+snap_next, make_next;", n)
        self.assertIsNotNone(m)
        bits = {"8": 8, "16": 16, "32": 32}.get(m.group(2) or "", 32)
        self.assertIn("s_de.make_next = 1 << 14;", n)
        self.assertGreater(bits - 1, 14)   # 1 << 14 is kept, not wrapped to 0


if __name__ == "__main__":
    unittest.main()
