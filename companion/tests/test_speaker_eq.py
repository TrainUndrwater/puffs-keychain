import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
try:
    import numpy as np
    import speaker_eq as eq
except ImportError:   # numpy/scipy live in .venv-voice
    np = None


@unittest.skipIf(np is None, "needs numpy and scipy (.venv-voice)")
class SpeakerEq(unittest.TestCase):
    def tone(self, hz, amp=0.05, sec=1.0):
        t = np.arange(int(eq.RATE * sec)) / eq.RATE
        return amp * np.sin(2 * np.pi * hz * t)

    def band(self, x, hz):
        s = np.abs(np.fft.rfft(x)); f = np.fft.rfftfreq(len(x), 1 / eq.RATE)
        return s[np.argmin(np.abs(f - hz))]

    def test_off(self):
        x = self.tone(440)
        self.assertIs(eq.shape(x, eq.settings("off")), x)
        self.assertIsNone(eq.settings("nope"))

    def test_level_and_ceiling(self):
        s = eq.settings("keychain")
        for amp in (0.01, 0.3, 0.9):
            y = eq.shape(self.tone(400, amp), s)
            self.assertLessEqual(np.abs(y).max(), s["limit"] + 1e-6)
            self.assertAlmostEqual(20 * np.log10(eq.speech_rms(y)), s["target_dbfs"], delta=2.5)

    def test_tilt(self):
        s = eq.settings("keychain", {"target_dbfs": -40, "bass_harmonics": 0})
        x = self.tone(60) + self.tone(350) + self.tone(3200)
        y = eq.shape(x, s)
        r = lambda hz: self.band(y, hz) / self.band(x, hz)
        self.assertLess(r(60), r(350) / 5)       # deep bass dropped (the speaker can't play it)
        self.assertGreater(r(350), r(3200) * 1.5)   # warm up, harsh down

    def test_virtual_bass_adds_harmonics(self):
        s = eq.settings("keychain", {"target_dbfs": -40})
        y = eq.shape(self.tone(120), s)
        self.assertGreater(self.band(y, 240), 3 * self.band(eq.shape(self.tone(120), {**s, "bass_harmonics": 0}), 240))

    def test_overrides(self):
        self.assertEqual(eq.settings("keychain", {"warmth_db": 6})["warmth_db"], 6.0)
        self.assertEqual(eq.settings("keychain", {"bogus": 1}), eq.settings("keychain"))


if __name__ == "__main__":
    unittest.main()
