"""A sheet's first frame apart from its animation (28 Dec): "sheet messages: first frame N ms, then F fps", so a cold
build wait doesn't read as low fps. The old "sheet messages on pals: F fps" line stays for fps_report."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class Split(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "ss.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(FW / "sheet_split_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.sheet_split.restype = ctypes.c_float
        cls.lib.sheet_split.argtypes = [ctypes.c_int, ctypes.c_int64, ctypes.c_int64, ctypes.c_int64, ctypes.POINTER(ctypes.c_int)]

    def split(self, frames, t0, f1, end):
        ms = ctypes.c_int()
        return round(self.lib.sheet_split(frames, t0, f1, end, ctypes.byref(ms)), 1), ms.value

    def test_cold_first_frame(self):
        # 300 ms build, then 20 frames at 60 fps (~333 ms): overall 21/633 ms = 33 fps; split says 300 ms, then 60
        fps, first = self.split(21, 0, 300_000, 300_000 + 20 * 16_667)
        self.assertEqual(first, 300)
        self.assertAlmostEqual(fps, 60.0, delta=0.1)

    def test_too_few(self):
        self.assertEqual(self.split(1, 0, 50_000, 60_000), (0.0, 50))
        self.assertEqual(self.split(0, 0, 0, 60_000), (0.0, 0))

    def test_wired(self):
        n = (FW / "nav.c").read_text()
        self.assertIn('use_log("sheet %s: first frame %d ms, then %.1f fps"', n)
        self.assertIn("if (!s_sm_frames++) s_sm_f1 = now;", n)
        self.assertIn('use_log("sheet %s on %s: %.1f fps (', n)   # fps_report's line unchanged
        self.assertIn('"sheet_split_logic.c"', (FW / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
