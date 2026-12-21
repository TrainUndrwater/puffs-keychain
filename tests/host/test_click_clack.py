"""The Click with the new speaker (owner, 17 Dec 11:06 AM): a brighter CLACK, louder at 100%, and
Click volume (its curve: test_click_curve.py) applied to the samples, not the codec."""
import os, unittest

A = open(os.path.join(os.path.dirname(__file__), '..', '..', 'firmware', 'main', 'audio.c')).read()


class ClickClack(unittest.TestCase):
    def test_bright_snap(self):
        self.assertIn('#define CLICK_PEAK     0.85f', A)
        for hz in ('3400', '5000', '2200'):
            self.assertIn(f'sinf(2 * (float)M_PI * {hz} * t)', A)
        self.assertNotIn('sinf(2 * (float)M_PI * 1400 * t)', A)   # the old lower knock is gone
        self.assertIn('buf[lead + i] = (int16_t)(f[i] / peak * CLICK_PEAK * gain * 32767);', A)

    def test_applied_when_played(self):
        self.assertIn('if (IS_TICK(v)) chime_play_gain(buf, n, audio_click_gain(audio_click_volume()));', A)
        self.assertNotIn('audio_volume() * audio_click_volume() / 100', A)
        self.assertIn('if (IS_TICK(v) && audio_click_volume() == 0) continue;', A)   # still silent at 0


if __name__ == '__main__':
    unittest.main()
