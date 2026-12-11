"""A hands-free turn in Messages that catches no words ends the conversation
(owner, 11 Dec 7:44: it chimed, listened, sent silence, showed thinking, and
listened again, over and over)."""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def simulate(new_logic: bool, seconds: int = 20) -> int:
    """Step model: each follow-up window hears a false 'voice' (noise), sends
    it, the Mac finds no words. Returns how many times it chimed to listen."""
    chimes, ended = 0, False
    t = 0.0
    while t < seconds:
        if ended:
            break
        chimes += 1           # the listening chime
        t += 0.5 + 0.6 + 1.7  # chime, false voice start, sent after the quiet
        t += 0.35             # the Mac: nothing said
        if new_logic:
            ended = True      # nothing said: the conversation ends
        t += 1.1              # the next follow-up window opens
    return chimes


class EmptyHandsFreeTest(unittest.TestCase):
    def test_old_logic_loops(self):
        self.assertGreater(simulate(False), 3)

    def test_new_logic_stops_after_one(self):
        self.assertEqual(simulate(True), 1)

    def test_source(self):
        main = (ROOT / "firmware/main/main.c").read_text()
        done = main[main.index("case EV_TALK_DONE:"):]
        done = done[:done.index("if (ev.arg == 0 && !ask_tap_started")]
        drop = done[done.index("if (ev.arg == 2 && ask_handsfree)"):done.index("if (ev.arg == 1 && ask_handsfree)")]
        for want in ("s_boot_ended = true;", "home_conv_until = 0;", "end_chime();", "break;"):
            self.assertIn(want, drop)
        noise = done[done.index("hands-free: only noise"):]
        self.assertIn("s_boot_ended = true;", noise)
        self.assertIn("end_chime();", noise)
        # and the listening gate respects it
        self.assertIn("!s_boot_ended && !watch_active() && talk == TALK_IDLE", main)
        # dropped asks post result 2
        talk = (ROOT / "firmware/main/talk.c").read_text()
        self.assertIn('result == 2 ? "dropped (too short)"', talk)


if __name__ == "__main__":
    unittest.main()
