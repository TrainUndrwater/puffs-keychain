"""19 Dec: the camera player's perf lines ("playermode", "camclip") also go to battery.log, which the bridge
copies every 30 minutes; real use has no serial. perf_logic.c is compiled and run here."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class PerfToBatlog(unittest.TestCase):
    def test_which_lines(self):
        so = pathlib.Path(tempfile.mkdtemp()) / "p.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "perf_logic.c")], check=True)
        f = ctypes.CDLL(str(so)).perf_line_to_batlog
        f.argtypes = [ctypes.c_char_p]
        f.restype = ctypes.c_bool
        self.assertTrue(f(b'{"k":"playermode","on_ms":12}'))
        self.assertTrue(f(b'{"k":"playermode_rebuild_fail","psram_free_kb":1}'))
        self.assertTrue(f(b'{"k":"camclip","frames":40}'))
        self.assertFalse(f(b'{"k":"alertpos","card":true}'))
        self.assertFalse(f(None))

    def test_wired(self):
        p = (FW / "perf.c").read_text()
        self.assertIn('if (to_log) use_log("perf %s", keep);', p)
        self.assertLess(p.index("xSemaphoreGive(s_mux);\n    if (to_log)"), len(p))   # logged after the lock is let go


if __name__ == "__main__":
    unittest.main()
