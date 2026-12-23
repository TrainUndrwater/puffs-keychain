"""Owner, 17 Dec 5:51 PM: with the Mac's lid closed an ask waited the whole timeout and said "took too
long". Now a closed or sleeping Mac is said fast and plainly: "Your Mac is asleep or offline."
"""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda f: (FW / f).read_text()


class MacOffline(unittest.TestCase):
    def test_known_offline_said_at_once(self):
        t = rd("talk.c")
        self.assertIn('#define MAC_OFFLINE_MSG "Your Mac is asleep or offline."', t)
        i = t.index("static void talk_task(void *arg)")
        body = t[i:]
        first = body.index("if (sync_connected() && mac_known_offline() && !mac_probe(CONNECT_MS)) {")
        self.assertLess(first, body.index("if (*s_typed) {"))   # before any upload or recording wait
        self.assertIn('fail_why("mac-offline", MAC_OFFLINE_MSG);\n        goto done;', body)

    def test_short_connect_then_long_wait(self):
        t = rd("talk.c")
        self.assertIn("#define CONNECT_MS      2500", t)
        self.assertEqual(t.count("esp_http_client_set_timeout_ms(c, CONNECT_MS);"), 2)   # tapped and spoken asks
        self.assertIn("esp_http_client_set_timeout_ms(c, REPLY_WAIT_MS);", t)

    def test_slow_vs_offline(self):
        t = rd("talk.c")
        f = t[t.index("static void fail_slow(const char *code)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("bool up = mac_probe(CONNECT_MS);", f)
        self.assertIn('up ? "Your Mac took too long. Try again." : MAC_OFFLINE_MSG', f)
        self.assertNotIn('fail_why("no-answer", "Your Mac took too long. Try again.")', t)   # always through fail_slow
        self.assertNotIn("Couldn't reach your Mac", t)

    def test_offline_known_from_status_polls(self):
        m = rd("mac_status.c")
        self.assertIn("bool mac_known_offline(void) { return s_gone || s_call_unreached; }", m)
        self.assertIn("if (!s_gone && mac_gone(failures, now - failing_since, live_busy())) {", m)   # 3 in a row, 15 s, no call
        self.assertIn("bool mac_probe(int timeout_ms)", m)

    def test_failure_buzzes(self):
        self.assertIn('ui_micro_buzz("Error", false);', rd("main.c"))   # every failed ask, this one too


class MusicHidesStatus(unittest.TestCase):
    """Owner, 17 Dec 5:49 PM: the status bar covered the speaker pill on Now playing."""
    def test_hold(self):
        self.assertIn("#define UI_STATUS_HOLD_MUSIC 2", rd("ui_status.h"))
        self.assertIn("ui_status_hold(UI_STATUS_HOLD_MUSIC, s_music && s_panel == s_music && !lv_obj_has_flag(s_music, LV_OBJ_FLAG_HIDDEN));", rd("nav.c"))


if __name__ == "__main__":
    unittest.main()
