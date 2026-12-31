"""Owner, 19 Dec 7:29 / 7:32 AM: no buzz on the BOOT press; Thinking plays once, the moment the listening
equalizer starts: in sprites_set_voice, before the arc's start, only on the off -> on edge, never repeating."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
S = (FW / "sprites.c").read_text()


class ListenStop(unittest.TestCase):
    def test_with_the_equalizer(self):
        f = S[S.index("void sprites_set_voice(bool on)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn('if (on && haptic_strength() > 0 && !ui_micro_tap_quiet()) haptic_play_named("thinking");', f)
        self.assertLess(f.index("if (s_voice_on == on) return;"), f.index('"thinking"'))   # once per start
        self.assertLess(f.index('"thinking"'), f.index("s_voice_on = on;"))                # buzz first
        self.assertEqual(S.count('haptic_play_named('), 1)
        u = (FW / "ui_micro.c").read_text()
        self.assertNotIn("THINK_MS", u)   # no repeating Thinking timer anywhere

    def test_not_on_boot_press(self):
        b = (FW / "buttons.c").read_text()
        self.assertNotIn('"Stop"', b)
        self.assertEqual(b.count("gpio_isr_handler_add("), 1)      # Force's Teach alone (29 Dec), and it only notes the time
        isr = b[b.index("static void mark_isr("):b.index("bool buttons_mark(bool on)")]
        self.assertNotIn("post", isr)


if __name__ == "__main__":
    unittest.main()
