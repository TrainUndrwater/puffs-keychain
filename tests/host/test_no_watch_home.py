"""The Watch home is gone (30 Dec: remove the "Faces / Watch" row, since Watch does nothing). Home is the
face; a choice left from before is cleared at boot, never read. Home's clock keeps its words."""
import ctypes
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware/main"


class NoWatchHome(unittest.TestCase):
    def test_no_row_no_code(self):
        for p in [*FW.glob("*.c"), *FW.glob("*.h"), FW / "CMakeLists.txt"]:
            self.assertNotRegex(p.read_text(), r"home_watch|\bs_home_pick\b|avatar_face\b|oswald_110_clock|inter_medium_40_date", p.name)

    def test_an_old_choice_is_cleared_never_read(self):
        self.assertIn('nvs_erase_key(nh, "home_layout")', (FW / "nav.c").read_text())
        for p in FW.glob("*.c"):
            self.assertNotRegex(p.read_text(), r'nvs_(get|set)_\w+\(\w+, "home_layout"', p.name)

    def test_home_clock_words(self):
        with tempfile.TemporaryDirectory() as d:
            so = Path(d) / "v.so"
            subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(FW / "voicechat_logic.c"), "-lm"], check=True)
            L = ctypes.CDLL(str(so))
            b = ctypes.create_string_buffer(12)
            for (h, m), want in {(0, 5): "12:05", (9, 5): "9:05", (12, 59): "12:59", (13, 0): "1:00", (23, 30): "11:30"}.items():
                L.vc_clock_text(h, m, b, ctypes.c_size_t(12))
                self.assertEqual(b.value.decode(), want)


if __name__ == "__main__":
    unittest.main()
