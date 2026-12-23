"""The record screen's strip shows what you say (owner photo, 19 Dec 12:53 PM: the speech bars were
almost all at full height). Each 85 ms pill is the window's RMS in dBFS, placed between a tracked noise
floor and speech level: silence is a dot, speech spreads over the range, under ~10% at full height,
whether the voice is close and loud or further away."""
import ctypes
import math
import pathlib
import random
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
HIST = 32   # VC_PILLS 31 + the one sliding in (owner 22 Dec 1:12 PM: the strip fills the pill)


class Strip(ctypes.Structure):
    _fields_ = [("hist", ctypes.c_uint8 * HIST), ("peak", ctypes.c_uint8), ("next_ms", ctypes.c_int64),
                ("pow_sum", ctypes.c_float), ("pow_n", ctypes.c_int), ("floor_db", ctypes.c_float),
                ("speech_db", ctypes.c_float), ("last", ctypes.c_uint8),
                ("n", ctypes.c_uint16), ("n_voiced", ctypes.c_uint16), ("n_hi", ctypes.c_uint16), ("n_dot", ctypes.c_uint16),
                ("sum_lvl", ctypes.c_float), ("sum_db", ctypes.c_float), ("max_db", ctypes.c_float),
                ("who", ctypes.c_uint8), ("other_floor", ctypes.c_float), ("other_speech", ctypes.c_float)]


def speech_db(seconds, gain_db, noise_db, seed=1):
    """One RMS reading per 16 ms audio frame: syllables (~180 ms, varied loudness) in words, pauses
    between, over a steady room noise."""
    rnd = random.Random(seed)
    out, t = [], 0.0
    while t < seconds:
        word = rnd.randint(2, 4)
        for _ in range(word):
            syl, peak = rnd.uniform(0.12, 0.25), rnd.uniform(-14, 0)
            for k in range(int(syl / 0.016)):
                env = math.sin(math.pi * k * 0.016 / syl)
                s = gain_db + peak + 20 * math.log10(max(env, 1e-3))
                out.append(10 * math.log10(10 ** (s / 10) + 10 ** (noise_db / 10)))
            t += syl
        gap = rnd.uniform(0.15, 0.5)
        out += [noise_db + rnd.uniform(-1, 1)] * int(gap / 0.016)
        t += gap
    return out


class Levels(unittest.TestCase):
    def test_recording_numbers_for_the_log(self):
        s = Strip()
        self.lib.vc_strip_reset(ctypes.byref(s), 0)
        for i, db in enumerate(speech_db(5, -26, -58)):
            self.lib.vc_strip_feed_db(ctypes.byref(s), db)
            self.lib.vc_strip_tick(ctypes.byref(s), i * 16)
        self.assertGreater(s.n, 50)
        self.assertGreater(s.n_voiced, 10)
        self.assertLessEqual(s.n_voiced + s.n_dot, s.n + s.n_voiced)
        self.assertGreater(s.max_db, -30)

    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "vc.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "voicechat_logic.c"), "-lm"], check=True)
        lib = cls.lib = ctypes.CDLL(str(so))
        S = ctypes.POINTER(Strip)
        lib.vc_strip_reset.argtypes = [S, ctypes.c_int64]
        lib.vc_strip_feed_db.argtypes = [S, ctypes.c_float]
        lib.vc_strip_tick.argtypes = [S, ctypes.c_int64]

    def run_strip(self, dbs):
        s = Strip()
        self.lib.vc_strip_reset(ctypes.byref(s), 0)
        out, now = [], 0
        for i, db in enumerate(dbs):
            self.lib.vc_strip_feed_db(ctypes.byref(s), db)
            now = i * 16
            if self.lib.vc_strip_tick(ctypes.byref(s), now):
                out.append(s.hist[HIST - 1] / 255)
        return out

    def check_spread(self, gain, noise):
        # 3:22-3:23 PM, the Claude app's strip as the feel: most bars short, a few tall, dots in the gaps
        lv = self.run_strip(speech_db(20, gain, noise))
        tall = sum(v > 0.80 for v in lv) / len(lv)
        bars = sorted(v for v in lv if v > 0.05)
        mid = bars[len(bars) // 2]
        self.assertLess(tall, 0.05, f"{tall:.0%} over 80%")
        self.assertGreater(mid, 0.15)
        self.assertLess(mid, 0.45, f"median bar {mid:.2f}")
        self.assertGreater(sum(v < 0.05 for v in lv) / len(lv), 0.15)      # the pauses are dots
        self.assertGreater(sum(v > 0.5 for v in bars) / len(bars), 0.05)   # but stress still stands out
        first = self.run_strip(speech_db(3, gain, noise))[:14]            # the first second isn't pinned
        self.assertLess(sum(v > 0.8 for v in first), 3, first)
        return mid, tall

    def test_close_loud_voice(self):
        self.check_spread(-12, -58)

    def test_normal_voice(self):
        self.check_spread(-26, -58)

    def test_quiet_voice_noisy_room(self):
        self.check_spread(-34, -50)

    def test_silence_is_dots(self):
        lv = self.run_strip([-58 + random.Random(2).uniform(-1, 1) for _ in range(400)])
        self.assertTrue(all(v < 0.05 for v in lv[5:]), lv[:20])
        lv = self.run_strip([-90.0] * 100)
        self.assertEqual(max(lv), 0)


if __name__ == "__main__":
    unittest.main()
