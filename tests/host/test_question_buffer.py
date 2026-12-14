"""Owner's card, 13 Dec: the ~1.9 MB question buffer is taken per question and given back after,
and a short PSRAM gives a shorter question, not a crash or a silent ask."""
import ctypes, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class QuestionBuffer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "al.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "audio_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.audio_ptt_size.restype = ctypes.c_size_t
        cls.lib.audio_ptt_size.argtypes = [ctypes.c_size_t] * 4

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_sizes(self):
        want, spare, mn = 16000 * 60, 32768, 16000 * 5
        f = self.lib.audio_ptt_size
        self.assertEqual(f(want, 4_000_000, spare, mn), want)              # room: the full minute
        self.assertEqual(f(want, 500_000, spare, mn), 500_000 - spare)     # short: what fits
        self.assertEqual(f(want, 100_000, spare, mn), 0)                   # under 5 s: none
        self.assertEqual(f(want, 10_000, spare, mn), 0)                    # no underflow

    def test_not_taken_at_boot(self):
        src = (FW / "audio.c").read_text()
        init = src[src.index("esp_err_t audio_init(void)"):]
        init = init[:init.index("\n}\n")]
        self.assertNotIn("heap_caps_malloc(PTT_MAX_SAMPLES", init)
        self.assertIn("audio_ptt_size(", src)
        self.assertIn("s_ptt_n + FRAME_SAMPLES <= s_ptt_cap", src)

    def test_given_back(self):
        talk = (FW / "talk.c").read_text()
        done = talk[talk.index("\ndone:"):]
        self.assertLess(done.index("audio_ptt_release();"), done.index("app_post(EV_TALK_DONE"))
        main = (FW / "main.c").read_text()
        self.assertEqual(main.count("audio_ptt_end(&n);"),
                         main.count("audio_ptt_end(&n);\n                    if (!talk_busy()) audio_ptt_release();"))
        src = (FW / "audio.c").read_text()
        rel = src[src.index("void audio_ptt_release(void)"):]
        rel = rel[:rel.index("\n}\n")]
        self.assertIn("!atomic_load(&s_ptt_on)", rel)   # never under the writer's feet


if __name__ == "__main__":
    unittest.main()
