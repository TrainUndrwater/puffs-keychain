"""The Click with the new speaker (owner, 17 Dec 11:06 AM): a brighter CLACK, louder at 100%, and
Click volume as even dB steps (-24 dB at 1% .. 0 dB at 100%) applied to the samples, not the codec."""
import math, os, re, unittest

A = open(os.path.join(os.path.dirname(__file__), '..', '..', 'firmware', 'main', 'audio.c')).read()


class ClickClack(unittest.TestCase):
    def test_bright_snap(self):
        self.assertIn('#define CLICK_PEAK     0.85f', A)
        for hz in ('3400', '5000', '2200'):
            self.assertIn(f'sinf(2 * (float)M_PI * {hz} * t)', A)
        self.assertNotIn('sinf(2 * (float)M_PI * 1400 * t)', A)   # the old lower knock is gone
        self.assertIn('buf[lead + i] = (int16_t)(f[i] / peak * CLICK_PEAK * gain * 32767);', A)

    def test_db_curve(self):
        self.assertIn('#define CLICK_DB_RANGE 24.0f', A)
        self.assertIn('return powf(10.0f, -CLICK_DB_RANGE * (100 - pct) / 99.0f / 20.0f);', A)
        g = lambda p: 10 ** (-24.0 * (100 - p) / 99.0 / 20.0)
        self.assertAlmostEqual(g(100), 1.0)
        self.assertAlmostEqual(20 * math.log10(g(1)), -24.0, places=3)
        self.assertGreater(20 * math.log10(g(50)), -13)   # half way is half the dB range, not inaudible

    def test_applied_when_played(self):
        self.assertIn('if (IS_TICK(v)) chime_play_gain(buf, n, audio_click_gain(audio_click_volume()));', A)
        self.assertNotIn('audio_volume() * audio_click_volume() / 100', A)
        self.assertIn('if (IS_TICK(v) && audio_click_volume() == 0) continue;', A)   # still silent at 0


if __name__ == '__main__':
    unittest.main()
