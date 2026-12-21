"""A talk press on the alert stack shows the listening arc (owner, 18 Dec 2:04 PM: "If I press
[talk] in the alerts UI the visualizer doesn't load"). The arc (sprites.c voice_tick) stays hidden
while Watching's stack is up, and the stack sits above it on the top layer, so the ask start in
main.c must slide the stack away before it listens."""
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

    def test_the_arc_still_hides_under_the_stack(self):
        # the reason the stack has to go: the arc never draws over it
        s = (M / "sprites.c").read_text()
        self.assertIn("watch_active() || watch_listening() || !(nav_on_home() || nav_chat_open())", s)
        self.assertIn("void watch_idle_close(const char *why);", (M / "watch.h").read_text())


if __name__ == "__main__":
    unittest.main()
