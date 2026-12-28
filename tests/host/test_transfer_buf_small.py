"""Card transfers (face uploads, file downloads) use a 4 KB internal DMA buffer, never 16 KB (26 Dec: internal RAM
fell to a 7 KB low during a face upload)."""
import unittest
from pathlib import Path

SYNC = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "sync.c").read_text()


class SmallBuf(unittest.TestCase):
    def test_no_16k_internal(self):
        self.assertNotIn("size_t cap = 16384;", SYNC)
        self.assertEqual(SYNC.count("size_t cap = 4096;"), 2)


if __name__ == "__main__":
    unittest.main()
