"""Perf work, 13 Dec: the chimes are kept as one channel (left and right were always the same
samples, stored twice in PSRAM) and doubled as they play. What reaches the speaker must be
sample-for-sample what the stereo copy held."""
import ctypes, random, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class ChimeMono(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "al.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "audio_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_pieces_played_equal_the_old_stereo_buffer(self):
        r = random.Random(7)
        n = 16000 * 760 // 1000 + 37   # a chime's length, not a multiple of the piece
        mono = [r.randint(-30000, 30000) for _ in range(n)]
        old = []   # as chime_render stored it before: buf[2i] = buf[2i+1] = x
        for x in mono:
            old += [x, x]
        m = (ctypes.c_int16 * n)(*mono)
        out = []
        piece = 512
        st = (ctypes.c_int16 * (piece * 2))()
        i = 0
        while i < n:   # chime_play's loop
            k = min(piece, n - i)
            self.lib.audio_mono_to_stereo(ctypes.byref(m, i * 2), st, ctypes.c_size_t(k))
            out += list(st[:k * 2])
            i += k
        self.assertEqual(out, old)

    def test_wired(self):
        a = (FW / "audio.c").read_text()
        # made as one channel, with the same sample expressions as before
        self.assertIn("buf[i] = (int16_t)x;", a)
        self.assertIn("for (int i = 0; i < n; i++) buf[i] = (int16_t)(m[i] * g);", a)
        self.assertNotIn("esp_codec_dev_write(s_spk, buf, n * 2 * sizeof(int16_t));\n        if (!s_spk_held)", a)
        play = a[a.index("static void chime_play(const int16_t *m, int n)"):]
        play = play[:play.index("\n}\n")]
        self.assertIn("audio_mono_to_stereo(m, s_chime_st, k);", play)
        self.assertIn("esp_codec_dev_write(s_spk, s_chime_st, k * 2 * sizeof(int16_t));", play)
        task = a[a.index("static void chime_task(void *arg)"):]
        task = task[:task.index("\n}\n")]
        self.assertIn("chime_play_counted(buf, n);", task)   # its gaps counted (27 Dec)
        # the piece buffer: 1 KB of internal RAM since 27 Dec (the chime choppy with PSRAM busy), was 2 KB of PSRAM
        self.assertIn("#define CHIME_PIECE 256", a)
        self.assertIn("static int16_t s_chime_st[CHIME_PIECE * 2];", a)


if __name__ == "__main__":
    unittest.main()
