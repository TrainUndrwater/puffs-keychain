"""29 Dec 10:50: the start chime stuttered and Messages was jerky as Add context opened a call from a camera alert.
The call's speaker task wrote its silence between the chime's pieces (no empty buffer, so "gaps 0"), and Messages'
older rows were built over the same second. The chime has the speaker to itself; the rows wait for the call to end."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda n: (FW / n).read_text()


def body(src, sig):
    i = src.index(sig)
    return src[i:src.index("\n}\n", i)]


class Chime(unittest.TestCase):
    def test_every_write_waits_for_the_chime(self):
        t = body(rd("live.c"), "static void speaker_task(void *arg)")
        self.assertEqual(t.count("audio_play(out, FRAME);"), 2)
        self.assertIn("if (audio_chime_done(0)) audio_play(out, FRAME);", t)      # Stopped: silence
        wait = t.index("if (!audio_chime_done(0)) { waited = true; vTaskDelay(pdMS_TO_TICKS(10)); continue; }")
        # before anything is taken from the ring or the say-again line, so no word is lost
        self.assertLess(wait, t.index("live_ring_get(&s_ring, out, FRAME);"))
        self.assertLess(wait, t.index("memcpy(out, s_again_pcm + pos"))
        self.assertLess(wait, t.rindex("audio_play(out, FRAME);"))
        self.assertLess(wait, t.index("audio_ref_realign();"))

    def test_the_wait_always_ends(self):
        self.assertIn("now - s_chime_asked_at < 3000", body(rd("audio.c"), "bool audio_chime_done(int tail_ms)"))
        self.assertIn("while (atomic_load(&s_spk_run) && !atomic_load(&s_stop))", rd("live.c"))   # a hang-up too

    def test_the_chime_is_asked_before_the_call(self):
        c = body(rd("live_chat.c"), "bool live_chat_press(const char *from)")
        self.assertLess(c.index("audio_chime(true);"), c.index("live_start("))


class Rows(unittest.TestCase):
    def test_logic(self):
        so = pathlib.Path(tempfile.mkdtemp()) / "cc.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(FW / "calm_call_logic.c")], check=True)
        f = ctypes.CDLL(str(so)).calm_rows_held
        f.restype, f.argtypes = ctypes.c_bool, [ctypes.c_bool, ctypes.c_int]
        self.assertTrue(f(True, 900))       # in a call, the newest rows in view
        self.assertFalse(f(True, 40))       # scrolled up to the top row: wanted now
        self.assertFalse(f(False, 900))     # no call: as before

    def test_wired(self):
        self.assertIn("calm_rows_held(calm_call_live(live_state()), (int)lv_obj_get_scroll_top(s_chat_list))",
                      body(rd("nav.c"), "static bool chat_fill_may(void)"))


if __name__ == "__main__":
    unittest.main()
