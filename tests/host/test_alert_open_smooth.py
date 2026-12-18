"""Owner, 17 Dec 4:07 PM: opening an alert, Messages dropped in, stalled about halfway for a
second, then carried on. The alert's bubble and pills were built while the drop-and-bounce ran
(nav_chat_open() is true from its first frame). Now they wait until Messages has settled."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()
WATCH = (FW / "watch.c").read_text()


class AlertOpensSmoothly(unittest.TestCase):
    def test_settled_waits_for_the_bounce(self):
        b = NAV[NAV.index("bool nav_chat_settled(void)"):]
        b = b[:b.index("\n}\n")]
        for part in ("s_v[SHEET_CHAT] >= 0.999f", "s_drag != DRAG_CHAT",
                     "!gp_spring_running(&s_v[SHEET_CHAT])", "!gp_spring_running(&s_pop)"):
            self.assertIn(part, b)

    def test_nothing_is_built_into_messages_mid_slide(self):
        self.assertIn("if (!*s_open_alert || !nav_chat_settled() || talk_busy()) return;", WATCH)
        self.assertIn("if (*s_prop_pending && nav_chat_settled() && !talk_busy() && nav_chat_alert(", WATCH)
        self.assertIn("if (nav_chat_settled() && !*s_prop_pending) post_alerts();", WATCH)
        self.assertNotIn("nav_chat_open() && !*s_prop_pending", WATCH)


if __name__ == "__main__":
    unittest.main()
