"""Owner, 17 Dec 4:07 PM: off Wi-Fi, an alert's Skip showed the failure line but didn't buzz.
Every failed ask or alert answer plays Error (two long buzzes), sound on or not, once."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
MAIN = (FW / "main.c").read_text()
LAB = (FW / "haptic_lab_logic.c").read_text()


class FailBuzz(unittest.TestCase):
    def test_failed_ask_buzzes_error_always(self):
        f = MAIN[MAIN.index("nav_chat_fail(talk_heard(), talk_last_error());"):][:600]
        self.assertIn('if (!ask_dismissed && !haptic_busy()) ui_micro_buzz("Error", false);', f)
        self.assertNotIn('ui_micro_buzz("Error", true)', MAIN)

    def test_alert_answers_take_the_ask_path(self):
        tap = MAIN[MAIN.index("case EV_CHAT_TAP:"):][:2200]
        self.assertIn("ask_tap_started = true;", tap)        # so a failure is reported, never dropped as a false wake
        self.assertIn("talk_start_text(word, tid)", tap)

    def test_error_is_two_long_buzzes(self):
        m = re.search(r'\{ "Error", "[^"]*", \w+, (\d+), \{ ([^\n]*) \} \}', LAB)
        steps = re.findall(r"\{ (\d+), (\d+) \}", m.group(2))
        on = [int(ms) for lv, ms in steps if int(lv) > 0]
        self.assertEqual(len(on), 2)
        self.assertTrue(all(ms >= 100 for ms in on))


if __name__ == "__main__":
    unittest.main()
