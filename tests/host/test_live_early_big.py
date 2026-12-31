"""27 Dec 19:00: a 4.2 s connect lost 84 ms of the first words (the 4 s buffer). Now 8 s while connecting when PSRAM
can spare it, freed once all of it went out; the kept 4 s one otherwise."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
RATE = 16000
FR = 320   # 20 ms pieces, as the capture task's


class Early(ctypes.Structure):
    _fields_ = [("buf", ctypes.POINTER(ctypes.c_int16)), ("cap", ctypes.c_uint32), ("r", ctypes.c_uint32),
                ("n", ctypes.c_uint32), ("quiet", ctypes.c_uint32), ("behind", ctypes.c_uint32),
                ("most", ctypes.c_uint32), ("lost", ctypes.c_uint32), ("floor_db", ctypes.c_float),
                ("heard", ctypes.c_bool)]


class EarlyBig(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "early.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(so), str(FW / "live_logic.c"), "-lm"],
                       check=True)
        L = ctypes.CDLL(str(so))
        L.live_early.argtypes = [ctypes.POINTER(Early), ctypes.POINTER(ctypes.c_int16), ctypes.c_size_t, ctypes.c_bool,
                                 ctypes.POINTER(ctypes.c_int16)]
        L.live_early.restype = ctypes.c_size_t
        L.live_early_big_ok.argtypes = [ctypes.c_size_t, ctypes.c_size_t]
        L.live_early_big_ok.restype = ctypes.c_bool
        L.live_early_drained.argtypes = [ctypes.POINTER(Early), ctypes.c_bool]
        L.live_early_drained.restype = ctypes.c_bool
        cls.L = L
        cls.BIG = 16000 * 8

    def call(self, cap, connect_s, speech_s):
        """speech from the press for speech_s, the call up at connect_s; every sample said is numbered"""
        buf = (ctypes.c_int16 * cap)()
        e = Early(buf=buf, cap=cap)
        out = (ctypes.c_int16 * FR)()
        said = 0
        t = 0
        drained_at = None
        while t < (connect_s + speech_s + 6) * RATE:
            talking = t < speech_s * RATE
            x = (ctypes.c_int16 * FR)(*([8000 if (i // 8) % 2 else -8000 for i in range(FR)] if talking else [0] * FR))
            said += FR if talking else 0
            up = t >= connect_s * RATE
            self.L.live_early(ctypes.byref(e), x, FR, up, out)
            if drained_at is None and self.L.live_early_drained(ctypes.byref(e), up):
                drained_at = t
            t += FR
        return e, said, drained_at

    def test_5_s_connect_4_s_speech_all_delivered(self):
        e, said, drained = self.call(self.BIG, 5, 4)
        self.assertEqual(e.lost, 0)
        self.assertGreaterEqual(e.most, said)     # all 4 s waited (and the pause after, 200 ms), none dropped
        self.assertIsNotNone(drained)             # then went out, and the buffer can go
        e4, _, _ = self.call(65536, 5, 4.5)       # the old 4 s one lost the oldest of 4.5 s
        self.assertGreater(e4.lost, 0)

    def test_9_s_connect_drops_the_oldest_and_counts_it(self):
        e, said, _ = self.call(self.BIG, 9, 9)
        self.assertGreater(e.lost, 0)
        # what didn't fit, the oldest: 1 s of the 9 (a 200 ms pause's tail kept too)
        self.assertGreaterEqual(e.lost, said - self.BIG)
        self.assertLessEqual(e.lost, said - self.BIG + 3200 + FR)
        self.assertEqual(e.most, self.BIG)

    def test_taken_only_with_room_to_spare(self):
        ok = self.L.live_early_big_ok
        b = self.BIG * 2
        self.assertTrue(ok(4 * 1024 * 1024, 2 * 1024 * 1024))
        self.assertFalse(ok(b + 511 * 1024, 2 * 1024 * 1024))   # the call's own ~300 KB wouldn't be left
        self.assertFalse(ok(4 * 1024 * 1024, b + 32 * 1024))     # no piece that big: the kept 4 s one

    def test_drained(self):
        e = Early(n=0)
        self.assertFalse(self.L.live_early_drained(ctypes.byref(e), False))   # still connecting
        self.assertTrue(self.L.live_early_drained(ctypes.byref(e), True))
        e.n = 5
        self.assertFalse(self.L.live_early_drained(ctypes.byref(e), True))

    def test_wired(self):
        s = (FW / "live.c").read_text()
        task = s[s.index("static void live_task"):s.index("bool live_start(")]
        self.assertLess(task.index("live_early_big_ok(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)"), task.index("audio_live(on_mic);"))
        # the big one is asked for before the small one is taken, which then isn't (30 Dec 8:41 AM: 803 KB free, the 128 KB one first, 3 s lost)
        self.assertLess(task.index("live_early_big_ok("), task.index("if (!big && !early_keep) early_keep = psram_top_alloc("))
        self.assertEqual(task.count("early_keep = psram_top_alloc("), 1)
        self.assertTrue(self.L.live_early_big_ok(803 * 1024, 589 * 1024))
        self.assertFalse(self.L.live_early_big_ok((803 - 128) * 1024, (589 - 128) * 1024))
        self.assertIn(": (live_early_t){ .buf = early_keep, .cap = LIVE_EARLY_CAP };", task)   # fails softly to 4 s
        self.assertIn("heap_caps_free(atomic_exchange(&s_early_big, NULL));", task)
        self.assertIn('"live early: %u ms said while connecting, %u ms lost, buffer %u KB"', task)
        mic = s[s.index("static void on_mic"):s.index("static live_level_t s_level;")]
        self.assertIn("live_early_drained(&s_early, up)", mic)
        self.assertIn("heap_caps_free(big);", mic)


if __name__ == "__main__":
    unittest.main()
