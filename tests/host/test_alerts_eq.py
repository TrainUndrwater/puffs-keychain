"""A talk press on the alert stack closes it before Puffs listens (18 Dec):
the stack sat over what shows that it listens."""
import re
import unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"


class AlertsEq(unittest.TestCase):
    def test_talk_press_closes_the_alert_stack(self):
        main = (M / "main.c").read_text()
        start = main.index("nav_close_extras();   // the answer plays out at home")
        listen = main.index("audio_ptt_begin_preroll();", start)
        block = main[start:listen]
        self.assertRegex(block, r"if \(watch_active\(\)\) watch_idle_close\(\"talk press\"\);")


if __name__ == "__main__":
    unittest.main()
