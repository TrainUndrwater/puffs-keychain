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
        self.assertIn("if (!bigfix_give(&s_fx, p)) bigpool_drop(&s_pool, p);", bb)   # a frame block back to its slot
        lg = (FW / "bigbuf_logic.c").read_text()
        self.assertIn("return n >= BB_MIN && (f->lent || !f->face_on);", lg)   # installer pieces: frame-sized, while lent


class MusicMaps(unittest.TestCase):
    def test_two_map_lines(self):
        m = (FW / "music.c").read_text()
        self.assertIn('#include "mem_note.h"', m)
        ms = m[m.index("void music_shown(void)"):]
        ms = ms[:ms.index("\n}\n")]
        self.assertGreater(ms.index('mem_map("music open");'), ms.index('use_log("music open: PSRAM'))
        self.assertIn("s_map_playing = false;", ms)
        a = m[m.index("static void art_show(uint16_t *px"):]
        a = a[:a.index("\n}\n")]
        self.assertIn('if (key && s_open && !s_map_playing && s_d && playing_now()) { s_map_playing = true; mem_map("music playing"); }', a)
        self.assertEqual(m.count('mem_map("music playing")'), 1)


if __name__ == "__main__":
    unittest.main()
