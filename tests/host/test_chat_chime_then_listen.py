"""Owner, 17 Dec 5:18 PM: "In chat, after you respond, play the chime and listen for my response".
After each answer in Messages the rising chime plays first; the mic opens only once it has played out
of the speaker (+150 ms, turn by turn), and the window to start talking counts from then."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda f: (FW / f).read_text()


class ChimeThenListen(unittest.TestCase):
    def test_chime_before_mic(self):
        m = rd("main.c")
        i = m.index("if (hf && !hf_chimed) {")
        blk = m[i:m.index("hf = false;", i)]
        self.assertIn("bool quiet = home_hf;", blk)               # Messages: never quiet
        self.assertIn("if (!quiet) audio_chime_loud(true);", blk)  # the chime is asked for first...
        self.assertLess(blk.index("audio_chime_loud(true)"), blk.index("hf_after = now_ms() +"))
        # ...and hf (the mic listening) is false on the tick the chime starts

    def test_mic_never_open_while_chime_plays(self):
        m = rd("main.c")
        self.assertIn("audio_speaker_quiet(150) && audio_chime_done(150);", m)
        a = rd("audio.c")
        c = a[a.index("static void chime(bool rising, bool loud)"):]
        c = c[:c.index("\n}\n")]
        self.assertIn("s_chime_pending = true;", c)   # pending from the moment it is asked for
        self.assertLess(c.index("s_chime_pending = true;"), c.index("xQueueSend(s_chime_q"))
        self.assertIn("if (!IS_TICK(v) && !uxQueueMessagesWaiting(s_chime_q)) {   // played out of the speaker", a)
        d = a[a.index("bool audio_chime_done(int tail_ms)"):]
        d = d[:d.index("\n}\n")]
        self.assertIn("if (s_chime_pending && now - s_chime_asked_at < 3000) return false;", d)
        self.assertIn("return now - s_chime_end_at >= tail_ms;", d)

    def test_window_counts_from_the_mic(self):
        m = rd("main.c")
        self.assertIn("if (late > 0) { chat_hf_until += late;", m)


if __name__ == "__main__":
    unittest.main()
