"""The Tell Puffs fold out of the camera player (28 Dec 19:06:17: 2269 kpx a frame, ~3x normal): while it moves and
settles the face's return and Messages' older-row backfill wait, and the fold moves as one picture in bands, as an
open does, so a missing 450 KB piece no longer means the live sheet."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda n: (FW / n).read_text()
SETTLE, MAX = 400, 4500


class Settling(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "cc.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(FW / "calm_call_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.calm_fold_settling.restype = ctypes.c_bool
        cls.lib.calm_fold_settling.argtypes = [ctypes.c_int64] * 3
        cls.lib.calm_face_back_held.restype = ctypes.c_bool
        cls.lib.calm_face_back_held.argtypes = [ctypes.c_bool] * 4

    def test_window(self):
        f = self.lib.calm_fold_settling
        self.assertFalse(f(0, 0, 10_000))                 # never folded
        self.assertTrue(f(1000, 0, 1300))                  # moving
        self.assertTrue(f(1000, 1400, 1400 + SETTLE - 1))  # settling
        self.assertFalse(f(1000, 1400, 1400 + SETTLE))     # settled
        self.assertFalse(f(1000, 0, 1000 + MAX))           # one never ended: bounded

    def test_face_held_by_the_fold_only_when_out(self):
        h = self.lib.calm_face_back_held
        self.assertTrue(h(False, True, False, True))
        self.assertFalse(h(False, False, False, True))     # a face on home is never stopped by it
        self.assertFalse(h(False, True, False, False))

    def test_wired(self):
        n = rd("nav.c")
        self.assertIn("if (nav_fold_settling()) return false;   // the Tell Puffs fold still landing", n)   # backfill waits
        self.assertIn("static EXT_RAM_BSS_ATTR ui_shot_t s_fold_pic;", n)
        self.assertIn("ui_shot_take(&s_fold_pic, s_chat_sheet, bands)", n)
        self.assertNotIn("lv_snapshot_take(s_chat_sheet", n)
        self.assertIn("atomic_store(&s_fold_t0_ms, fold_now_ms());", n)
        self.assertGreaterEqual(n.count("fold_mark_end();"), 3)   # fold_end, open_over (cut short), landed
        self.assertIn("nav_fold_settling())", rd("sprites.c"))


if __name__ == "__main__":
    unittest.main()
