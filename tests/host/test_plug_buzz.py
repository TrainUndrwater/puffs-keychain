"""20 Dec 7:01 PM: plugging in USB plays "Purr, quick" (Music up from 19 Dec 3:41 PM). Once per real plug-in,
3 s apart at most, never on a cable's bounce, in the quiet hours, at boot, over the Haptics app or another buzz."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class Plug(ctypes.Structure):
    _fields_ = [("in_", ctypes.c_int8), ("next", ctypes.c_int8), ("since", ctypes.c_int64)]


class PlugLogic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "p.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "plug_logic.c")], check=True)
        lib = ctypes.CDLL(str(so))
        e = cls.edge = lib.plug_in_edge
        e.argtypes = [ctypes.POINTER(Plug), ctypes.c_bool, ctypes.c_int64]
        e.restype = ctypes.c_bool
        f = lib.plug_buzz_ok
        f.argtypes = [ctypes.c_bool] * 4 + [ctypes.c_int64, ctypes.c_int64]
        f.restype = ctypes.c_bool
        cls.f = f

    def test_PlugInPurrs(self):
        self.assertTrue(self.f(True, False, False, False, 100000, -1))
        self.assertTrue(self.f(True, False, False, False, 100000, 96000))
        self.assertFalse(self.f(True, False, False, False, 100000, 98500))   # a flaky cable: one buzz
        self.assertFalse(self.f(True, False, True, False, 100000, -1))      # the Haptics app
        self.assertFalse(self.f(True, False, False, True, 100000, -1))      # another buzz playing

    def purrs(self, usb_at, quiet=False, until=20000):
        """usb_at(ms) -> plugged in. The main loop as it is: a reading every 2 s, 500 ms while a change settles."""
        p, last, out, t = Plug(-1, -1, 0), -1, [], 0
        while t < until:
            if self.f(self.edge(p, usb_at(t), t), quiet, False, False, t, last):
                last = t
                out.append(t)
            t += 500 if p.next >= 0 else 2000
        return out

    def test_OnePurrPerPlugIn(self):
        self.assertEqual(self.purrs(lambda t: t >= 3000), [4500])                       # in at 3 s, seen at 4, sure at 4.5
        self.assertEqual(len(self.purrs(lambda t: 3000 <= t < 9000 or t >= 13000)), 2)   # out and in again: two
        self.assertEqual(self.purrs(lambda t: t < 7000), [])                            # unplugging: none

    def test_NoneAtBootOrOnABounce(self):
        self.assertEqual(self.purrs(lambda t: True), [])
        self.assertEqual(self.purrs(lambda t: 3900 <= t < 4300), [])        # in for a moment only
        self.assertEqual(self.purrs(lambda t: not 3900 <= t < 4300), [])    # out for a moment only

    def test_NoneOvernight(self):
        self.assertEqual(self.purrs(lambda t: t >= 3000, quiet=True), [])

    def test_PlugInQuietAtNight(self):
        self.assertFalse(self.f(True, True, False, False, 100000, -1))
        m = (FW / "main.c").read_text()
        self.assertIn("bool quiet = time(NULL) < 1700000000 || cam_quiet_now();", m)

    def test_WiredIn(self):
        self.assertFalse(self.f(False, False, False, False, 100000, -1))
        m = (FW / "main.c").read_text()
        self.assertIn("bool in = p.ok && plug_in_edge(&plug, p.usb, now_ms);", m)
        self.assertIn("plug_buzz_ok(in, quiet, hlab_showing(), haptic_busy(), now_ms, last_plug_buzz)", m)
        self.assertIn('ui_micro_buzz("Purr, quick", false);', m)   # as tuned in Taps, in Silent too
        self.assertIn("(plug_settling(&plug) ? PLUG_SETTLE_MS : 2000)", m)
        self.assertNotIn('haptic_play_named("music.up")', m)
        self.assertIn('{ "Purr, quick", ', (FW / "haptic_lab_logic.c").read_text())
        self.assertIn('"plug_logic.c"', (FW / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
