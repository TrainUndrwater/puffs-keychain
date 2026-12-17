"""Silent's bell (16 Dec 6:17 PM): the one-shot ring's timing (bell_anim.c) against the person's
numbers, the pre-drawn frames (tools/make_bell_icon.py -> icon_bell.c) matching it, and the
wiring: the drawer pill rings on a tap, the home status icon never animates."""
import ctypes, math, re, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


def want_angle(t):
    return 18 * math.exp(-t / 110) * math.sin(2 * math.pi * t / 160) if 0 <= t < 320 else 0.0


class BellTiming(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "bell.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "bell_anim.c"), "-lm"], check=True)
        L = cls.lib = ctypes.CDLL(str(so))
        for f in ("bell_angle_deg", "bell_clapper_deg"):
            getattr(L, f).argtypes = [ctypes.c_int]
            getattr(L, f).restype = ctypes.c_float
        L.bell_slash.argtypes = [ctypes.c_bool, ctypes.c_int]
        L.bell_slash.restype = ctypes.c_float
        L.bell_frames.argtypes = [ctypes.c_bool]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_swing(self):
        for t in range(0, 480, 5):
            self.assertAlmostEqual(self.lib.bell_angle_deg(t), want_angle(t), places=3, msg=t)
            self.assertAlmostEqual(self.lib.bell_clapper_deg(t), 0.78 * want_angle(t), places=3)
        self.assertEqual(self.lib.bell_angle_deg(0), 0)
        self.assertLess(max(abs(self.lib.bell_angle_deg(t)) for t in range(320)), 18)

    def test_slash(self):
        S = self.lib.bell_slash
        self.assertEqual((S(True, 0), S(True, 300), S(True, 440)), (0, 0, 1))   # on: draws in 300..440 ms
        self.assertAlmostEqual(S(True, 370), 0.5, places=3)
        self.assertEqual((S(False, 0), S(False, 140), S(False, 320)), (1, 0, 0))  # off: wipes away by 140 ms

    def test_frames_are_short_and_end_at_rest(self):
        on, off = self.lib.bell_frames(True), self.lib.bell_frames(False)
        self.assertEqual((on, off), (12, 9))
        self.assertLessEqual((on - 1) * 40, 450)                 # about 0.45 s, once
        last_on, last_off = (on - 1) * 40, (off - 1) * 40
        self.assertEqual((self.lib.bell_angle_deg(last_on), self.lib.bell_slash(True, last_on)), (0, 1))
        self.assertEqual((self.lib.bell_angle_deg(last_off), self.lib.bell_slash(False, last_off)), (0, 0))

    def test_drawn_frames_match(self):
        src = (FW / "icon_bell.c").read_text()
        self.assertIn("icon_bell_on[12]", src)
        self.assertIn("icon_bell_off[9]", src)
        drawn = [float(x) for x in re.search(r"angles \(deg\) per frame, for the host test: (.*)", src).group(1).split()]
        self.assertEqual(len(drawn), 12)
        for i, a in enumerate(drawn):
            self.assertAlmostEqual(a, want_angle(i * 40), places=1)
        tool = (FW.parents[1] / "tools" / "make_bell_icon.py").read_text()
        self.assertIn("SWING_MS, SWING_DEG, DECAY_MS, PERIOD_MS, LAG = 320, 18.0, 110.0, 160.0, 0.22", tool)
        self.assertIn("SLASH_IN0, SLASH_IN1, SLASH_OUT1 = 300, 440, 140", tool)


class BellWiring(unittest.TestCase):
    def test_pill_rings_once_on_a_tap(self):
        nav = (FW / "nav.c").read_text()
        cb = nav[nav.index("static void incog_cb"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn("bell_ring(audio_incognito());", cb)
        self.assertIn("haptic_play(audio_incognito() ? HAPTIC_SILENT_ON : HAPTIC_SILENT_OFF);", cb)
        self.assertIn("lv_timer_create(bell_tick, BELL_FRAME_MS, NULL);", nav)
        self.assertIn("bell_stop();", nav[nav.index("static void bell_tick"):nav.index("static void bell_ring")])
        self.assertNotIn("icon_incognito", nav)

    def test_home_icon_is_static(self):
        av = (FW / "avatar.c").read_text()
        self.assertIn("lv_image_set_src(s_batt_incog, &icon_bell_slash_20);", av)
        self.assertNotIn("icon_bell_on", av)
        self.assertNotIn("icon_incognito", av)
        self.assertFalse((FW / "icon_incognito.c").exists())


if __name__ == "__main__":
    unittest.main()
