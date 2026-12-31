"""29 Dec: Messages scrolled at 12-13 fps in a talk against 22 outside one, the same area redrawn. Every fps line in a talk,
and every Messages scroll, is followed by who had the two cores, so the next fix is chosen from numbers."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda n: (FW / n).read_text()


class Load(ctypes.Structure):
    _fields_ = [("us", ctypes.c_uint32 * 9), ("idle", ctypes.c_uint32 * 2)]


class CoreLoad(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.d.name) / "l.so"
        subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-shared", "-fPIC", "-o", so, FW / "core_load_logic.c"], check=True)
        cls.l = ctypes.CDLL(str(so))
        cls.l.core_load_due.restype = ctypes.c_bool

    def line(self, a, b, ms, name=b"messages scroll", n=150):
        o = ctypes.create_string_buffer(n)
        k = self.l.core_load_line(o, ctypes.c_size_t(n), name, ms, ctypes.byref(a), ctypes.byref(b))
        self.assertEqual(k, len(o.value))
        return o.value.decode()

    def test_shares(self):
        a, b = Load(), Load()
        for i in range(9): a.us[i] = 0xFFFFFF00   # about to wrap
        for i, p in enumerate((20, 60, 30, 15, 0, 0, 5, 0, 0)): b.us[i] = (a.us[i] + p * 10000) & 0xFFFFFFFF
        b.idle[0], b.idle[1] = 50000, 400000
        self.assertEqual(self.line(a, b, 1000),
                         "cores: messages scroll 1000 ms; free 5/40%, screen 20, drawing 60, mic 30, opus 15, net 5, rest 25")

    def test_a_task_made_in_between_is_not_a_guess(self):
        a, b = Load(), Load()
        b.us[3] = 900000
        self.assertNotIn("opus", self.line(a, b, 1000))

    def test_too_short_and_cut(self):
        a, b = Load(), Load()
        self.assertEqual(self.line(a, b, 40), "")
        self.assertEqual(len(self.line(a, b, 1000, n=30)), 29)

    def test_when(self):
        self.assertTrue(self.l.core_load_due(b"messages scroll", False))   # outside a talk too: what to compare with
        self.assertFalse(self.l.core_load_due(b"drawer sheet", False))
        self.assertTrue(self.l.core_load_due(b"talk bar", True))
        self.assertFalse(self.l.core_load_due(None, True))

    def test_wired(self):
        m = rd("ui_meas.c")
        self.assertIn("s_loads = core_load_due(name, live_busy());", m)
        self.assertLess(m.index("fps, %d kpx/fr"), m.index("core_load_line("))
        c = rd("core_load.c")
        self.assertIn("vTaskGetInfo(t, &s, pdFALSE, eReady);", c)   # pdFALSE: a scan of every stack would itself be a stop
        cm = rd("CMakeLists.txt")
        self.assertTrue('"core_load.c"' in cm and '"core_load_logic.c"' in cm)
        # the names are the tasks' own
        src = "".join(p.read_text() for p in FW.glob("*.c"))
        for t in ("capture", "livemic", "livertc", "livespk", "sprites"):
            self.assertIn(f'"{t}"', c)
            self.assertRegex(src, rf'xTaskCreate\w+\(\w+, "{t}"')


if __name__ == "__main__":
    unittest.main()
