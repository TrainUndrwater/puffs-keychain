"""27 Dec: the start chime choppy just after a restart, a call starting beside it (PSRAM 72-82 KB, the face's card
reads up to 906 ms). Each chime now says its gaps ("chime: N pieces, gaps G, worst W ms", from the I2S driver's
empty-buffer event), copies its pieces through internal RAM, and a call waits (100 ms at most) for the chime's first
60 ms to be in the speaker's queue before it starts. The face's card reads are not paused and no priority changes."""
import pathlib, subprocess, tempfile, unittest

M = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def rd(n):
    return (M / n).read_text()


def body(src, sig):
    i = src.index(sig)
    return src[i:src.index("\n}\n", i)]


MODEL = r'''
#include <assert.h>
#include <stdio.h>
#include "chime_gap_logic.h"
int main(void)
{
    chime_gap_t g = { 0 };
    chime_gap_piece(&g, 40);            /* the idle queue overflowed all along before the first piece: no gap */
    assert(g.gaps == 0 && g.pieces == 1);
    chime_gap_piece(&g, 0);
    chime_gap_piece(&g, 2);             /* two empty 15 ms buffers between pieces */
    chime_gap_piece(&g, 0);
    chime_gap_piece(&g, 1);
    assert(g.pieces == 5 && g.gaps == 2 && g.worst_bufs == 2);
    assert(chime_gap_worst_ms(&g, 240 * 4, 16000) == 30);   /* 240 stereo frames at 16 kHz: 15 ms each */
    assert(chime_gap_worst_ms(&g, 960, 0) == 0);
    assert(chime_cushion_samples(16000, 16000, 60) == 960);
    assert(chime_cushion_samples(500, 16000, 60) == 500);    /* a short chime: all of it */
    puts("ok");
    return 0;
}
'''


class Gap(unittest.TestCase):
    def test_model(self):
        with tempfile.TemporaryDirectory() as d:
            c, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
            c.write_text(MODEL)
            subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I", str(M), str(c),
                            str(M / "chime_gap_logic.c"), "-o", str(exe)], check=True)
            self.assertEqual(subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.strip(), "ok")

    def test_counted_and_logged(self):
        a = rd("audio.c")
        p = body(a, "static void chime_play_counted(const int16_t *m, int n)")
        self.assertIn("chime_gap_piece(&g, atomic_exchange(&s_ovf_run, 0));", p)
        self.assertLess(p.index("chime_gap_piece("), p.index("esp_codec_dev_write("))
        self.assertIn('use_log("chime: %d pieces, gaps %d, worst %d ms, written in %d of %d ms"', p)
        self.assertIn("s_cushion_at = esp_timer_get_time() / 1000;", p)
        self.assertIn("else chime_play_counted(buf, n);", a)
        self.assertIn("static bool IRAM_ATTR tx_ovf_cb(", a)
        self.assertIn(".on_send_q_ovf = tx_ovf_cb", a)
        self.assertIn("info.dir == I2S_DIR_TX", a)
        self.assertIn("static int16_t s_chime_st[CHIME_PIECE * 2];", a)      # internal now
        self.assertNotIn("EXT_RAM_BSS_ATTR int16_t s_chime_st", a)
        for inc in ('"driver/i2s_common.h"', '"chime_gap_logic.h"', "<stdatomic.h>", '"use_log.h"'):
            self.assertIn("#include " + inc, a)
        cm = rd("CMakeLists.txt")
        self.assertIn('-Wl,--wrap=i2s_channel_enable', cm)
        self.assertIn('"chime_gap_logic.c"', cm)
        self.assertIn("esp_driver_i2s", cm)
        self.assertIn("int audio_chime_cushion(int max_ms);", rd("audio.h"))

    def test_a_talks_speaker_counted_too(self):
        """31 Dec: a talk's voice stuttered with its ring never empty: the speaker's own queue is counted, only while Puffs
        speaks, and never the idle queue before it; its task goes before the connection, the encoder and the screen"""
        l = rd("live.c")
        p = body(l, "static void speaker_task(void *arg)")
        self.assertIn("chime_gap_piece(&s_stut, s_spk_db > -55 ? empty : 0);", p)
        self.assertLess(p.index("audio_ran_empty(&s_stut_ms)"), p.index("audio_play(out, FRAME);        // waits"))
        self.assertEqual(p.count("s_stut.pieces = 0;"), 2)      # after the chime, and with Silent on
        self.assertIn('xTaskCreateWithCaps(speaker_task, "livespk", 4096, NULL, 8, NULL,', l)
        self.assertIn('"live speaker: ran empty %d times while Puffs spoke, worst %d ms"', l)
        self.assertIn("return atomic_exchange(&s_ovf_run, 0);", body(rd("audio.c"), "uint32_t audio_ran_empty(int *ms_each)"))

    def test_call_after_the_cushion(self):
        c = body(rd("live_chat.c"), "bool live_chat_press(const char *from)")
        self.assertLess(c.index("audio_chime(true);"), c.index("audio_chime_cushion(CALL_CHIME_WAIT_MS);"))
        self.assertLess(c.index("audio_chime_cushion(CALL_CHIME_WAIT_MS);"), c.index("live_start("))
        self.assertLess(c.index("if (talk_busy() || live_busy()) return false;"), c.index("audio_chime(true);"))
        self.assertEqual(c.count("audio_chime(true);"), 1)
        self.assertIn("#define CALL_CHIME_WAIT_MS 100", rd("live_chat.c"))
        # no pause of the face's reads, no priority games
        a = body(rd("audio.c"), "int audio_chime_cushion(int max_ms)")
        self.assertNotIn("sprites", a)
        self.assertNotIn("vTaskPrioritySet", a)


if __name__ == "__main__":
    unittest.main()
