"""However a call ends, the keychain closes its own connection to OpenAI (21 Dec: their hang-up address is documented for
phone calls only), and OpenAI's data channel stays open for the whole call."""
import pathlib, re, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
L, R, M = ((FW / f).read_text() for f in ("live.c", "live_rtc.c", "main.c"))


def body(t, head):
    i = t.index(head)
    return t[i:t.index("\n}\n", i)]


class AlwaysCloses(unittest.TestCase):
    def test_every_end_goes_through_the_close(self):
        run = body(L, "static bool run_link(char *sdp, int64_t began)")
        after = run[run.index("live_rtc_open(&ev)"):]
        work, done = after.split("\ndone:\n")
        self.assertNotRegex(work, r"\breturn\b")                      # nothing leaves early once it's open
        self.assertGreater(done.index("return again;"), done.index("live_rtc_close();"))
        self.assertEqual(done.count("return"), 1)
        self.assertIn("if (opened) {", done)
        self.assertIn("live_rtc_close();", done)
        for why in ("Couldn't get the call ready", "Your Mac isn't answering", "Your Mac had a problem", "Live voice is off",
                    "Lost your Mac", "Silent is on", "The connection to OpenAI dropped", "OpenAI didn't answer", "That was ten minutes"):
            self.assertIn(why, work)                                  # each is before the close
        self.assertIn("while (!atomic_load(&s_stop)) {", work)        # you hung up, left Messages, a quiet minute, or the Mac said stop

    def test_a_failed_start_closes_too(self):
        i = R.index("bool live_rtc_open(")
        self.assertIn("live_rtc_close();\n    return false;", R[i:R.index("const char *live_rtc_offer(")])

    def test_the_close_ends_the_connection_after_its_tasks(self):
        c = body(R, "void live_rtc_close(void)")
        self.assertLess(c.index("while (atomic_load(&s_tasks) > (stays ? 1 : 0))"), c.index("esp_peer_close(s_peer)"))

    def test_a_restart_for_an_update_hangs_up_first(self):
        i = M.index("if (ota_restart_wanted() && !audio_note_active()) {")
        b = M[i:M.index("esp_restart();", i)]
        self.assertIn("live_stop();", b)
        self.assertIn("live_busy()", b)

    def test_the_data_channel_stays(self):
        self.assertIn(".enable_data_channel = true", R)
        self.assertIn('.label = "oai-events"', R)
        self.assertNotIn("close_data_channel", R)


if __name__ == "__main__":
    unittest.main()
