"""Click volume (owner, 20 Dec 6:17 PM: too loud, only the bottom ~20 % useful): the loudest quarter is
trimmed and the quiet end gets more of the slider. The real click_curve.h, compiled here."""
import ctypes
import math
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


def old_gain(p):   # the 17 Dec curve
    return 10 ** (-24.0 * (100 - p) / 99.0 / 20.0) if p > 0 else 0.0


def db(g):
    return 20 * math.log10(g)


class ClickCurve(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        c, so = Path(cls.tmp.name) / "c.c", Path(cls.tmp.name) / "c.so"
        c.write_text('#include "click_curve.h"\n'
                     'float gain(int p) { return click_curve_gain(p); }\n'
                     'int from_old(int p) { return click_curve_from_old(p); }\n')
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(so), str(c), "-lm"], check=True)
        L = ctypes.CDLL(str(so))
        L.gain.restype = ctypes.c_float
        cls.gain, cls.from_old = staticmethod(L.gain), staticmethod(L.from_old)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_ends(self):
        self.assertEqual(self.gain(0), 0.0)
        self.assertAlmostEqual(self.gain(1), old_gain(1), places=5)       # the quietest is as audible as before
        self.assertAlmostEqual(self.gain(100), old_gain(75), places=5)    # the loudest quarter is gone
        self.assertEqual(self.gain(200), self.gain(100))

    def test_always_louder_upwards(self):
        g = [self.gain(p) for p in range(101)]
        self.assertTrue(all(b > a for a, b in zip(g, g[1:])))

    def test_more_steps_at_the_quiet_end(self):
        # steps as quiet as the old bottom 20 %: 20 before; 25 % more than the trim alone gives (26)
        low = sum(1 for p in range(1, 101) if self.gain(p) <= old_gain(20) * 1.0001)
        self.assertGreaterEqual(low, 33)

    def test_a_saved_value_keeps_its_loudness(self):
        self.assertEqual(self.from_old(0), 0)
        for old in range(1, 75):
            new = self.from_old(old)
            self.assertTrue(1 <= new <= 100)
            d = db(self.gain(new)) - db(old_gain(old))
            self.assertLess(d, 0.01, old)        # never louder
            self.assertGreater(d, -0.3, old)     # within a step
        for old in range(75, 101):
            self.assertEqual(self.from_old(old), 100)

    def test_wired_in(self):
        a = (FW / "audio.c").read_text()
        self.assertIn("float audio_click_gain(int pct) { return click_curve_gain(pct); }", a)
        self.assertIn('if (nvs_get_u8(h, "click_vol2", &v) != ESP_OK && nvs_get_u8(h, "click_vol", &old) == ESP_OK)', a)
        self.assertIn("v = (uint8_t)click_curve_from_old(old);", a)
        self.assertIn('nvs_set_u8(h, "click_vol2", (uint8_t)s_click_vol)', a)
        self.assertNotIn('nvs_set_u8(h, "click_vol",', a)   # the old value is never overwritten in new units


if __name__ == "__main__":
    unittest.main()
