"""27 Dec: the side buttons' dimmed volume screen goes at once on a swipe down, and only that; never while the ring is held,
and it never sends a volume."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
M = (FW / "music.c").read_text()


class VolumeScreen(unittest.TestCase):
    def test_swipe(self):
        with tempfile.TemporaryDirectory() as tmp:
            so = Path(tmp) / "ml.so"
            subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c"), "-lm"], check=True)
            L = ctypes.CDLL(str(so))
            f = L.music_vg_swipe_dismiss
            f.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_int, ctypes.c_int]
            f.restype = ctypes.c_bool
            V, PAGE = L.music_swipe_way(2, 30), L.music_swipe_way(30, 2)
            self.assertTrue(f(True, False, V, 30))
            self.assertFalse(f(True, True, V, 30))    # the ring held: never
            self.assertFalse(f(False, False, V, 30))  # not up: home as ever
            self.assertFalse(f(True, False, V, -30))
            self.assertFalse(f(True, False, PAGE, 30))

    def test_wired(self):
        i = M.rindex("static void drag_tick(lv_timer_t *t)")
        self.assertIn("music_vg_swipe_dismiss(s_vg_on && s_vg_dir >= 0, s_ring_held, g, dy)", M[i:M.index("\n}\n", i)])


if __name__ == "__main__":
    unittest.main()
