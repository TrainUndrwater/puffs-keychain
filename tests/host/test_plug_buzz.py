"""19 Dec 3:41 PM: "whenever I plug in Puffs ... the music up vibration ... like it's powering up". Once per real
plug-in, 3 s apart at most, never in the quiet hours, at boot, over the Haptics app or another buzz."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class PlugLogic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "p.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "plug_logic.c")], check=True)
        f = ctypes.CDLL(str(so)).plug_buzz_ok
        f.argtypes = [ctypes.c_bool] * 4 + [ctypes.c_int64, ctypes.c_int64]
        f.restype = ctypes.c_bool
        cls.f = f

    def test_PlugInPlaysMusicUp(self):
        self.assertTrue(self.f(True, False, False, False, 100000, -1))
        self.assertTrue(self.f(True, False, False, False, 100000, 96000))
        self.assertFalse(self.f(True, False, False, False, 100000, 98500))   # a flaky cable: one buzz
        self.assertFalse(self.f(True, False, True, False, 100000, -1))      # the Haptics app
        self.assertFalse(self.f(True, False, False, True, 100000, -1))      # another buzz playing

    def test_PlugInQuietAtNight(self):
        self.assertFalse(self.f(True, True, False, False, 100000, -1))
        m = (FW / "main.c").read_text()
        self.assertIn("bool quiet = time(NULL) < 1700000000 || cam_quiet_now();", m)

    def test_NoPlugBuzzOnBoot(self):
        self.assertFalse(self.f(False, False, False, False, 100000, -1))
        m = (FW / "main.c").read_text()
        self.assertIn("bool plugged_edge = p.ok && was_batt == 1 && !on_battery;", m)   # never at boot or after OTA (-1)
        self.assertIn("plug_buzz_ok(plugged_edge, quiet, hlab_showing(), haptic_busy(), now_ms, last_plug_buzz)", m)
        self.assertIn('haptic_play_named("music.up");', m)
        self.assertIn('"plug_logic.c"', (FW / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
