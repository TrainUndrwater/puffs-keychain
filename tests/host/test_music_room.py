"""Room for an install with Music open (26 Dec: PSRAM 128 KB free, largest 62 KB, the install's 128 KB piece failed
"no memory"): the installer's pieces take a free frame block first (bigbuf), given back to its slot after, never
freed into the heap; and Music logs two PSRAM maps a visit (open, first cover as it plays)."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class InstallerPieces(unittest.TestCase):
    def test_pieces_from_bigbuf(self):
        ota = (FW / "ota.c").read_text()
        self.assertIn('#include "bigbuf.h"', ota)
        tb = ota[ota.index("static void take_bufs("):]
        tb = tb[:tb.index("\n}\n")]
        # 27 Dec: two 256 KB, else the biggest that fit down to one of 4 KB (ota_space_logic.c, test_ota_space.py)
        self.assertIn("ota_take_pieces(piece_get, bigbuf_drop, buf, buf2);", tb)
        self.assertIn("static void *piece_get(size_t n) { return bigbuf_get(n, false); }", ota)
        self.assertNotIn("heap_caps_malloc", tb)
        pt = ota[ota.index("static void pull_task(void *arg)"):]
        pt = pt[:pt.index("\n}\n")]
        self.assertIn("bigbuf_drop(buf2);", pt)
        self.assertIn("bigbuf_drop(buf);", pt)
        self.assertNotIn("free(buf", pt)   # a frame block is never freed into the heap

    def test_bigbuf_never_frees_a_frame_block(self):
        bb = (FW / "bigbuf.c").read_text()
        self.assertIn("if (!fixed && drop) bigpool_drop(&s_pool, p);", bb)   # a frame block back to its slot
        lg = (FW / "bigbuf_logic.c").read_text()
        self.assertIn("return n >= BB_MIN && (f->lent || !f->face_on);", lg)   # installer pieces: frame-sized, while lent


class MusicMaps(unittest.TestCase):
    def test_no_walk_through_memory(self):   # 31 Dec: before the slide and in the first cover's fade, one step 114-158 ms
        self.assertNotIn("mem_map(", (FW / "music.c").read_text())


if __name__ == "__main__":
    unittest.main()
