"""Owner, 17 Dec 5:56 PM: with the screen turned, the top button (PWR) should talk and BOOT rest."""
import re
import unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"


class SwapButtons(unittest.TestCase):
    def test_on_by_default(self):
        k = (M / "Kconfig.projbuild").read_text()
        i = k.index("config PUFFS_SWAP_BUTTONS")
        self.assertIn("default y", k[i:i + 300])

    def test_pwr_talks_boot_rests(self):
        c = (M / "buttons.c").read_text()
        sw = c[c.index("#ifdef CONFIG_PUFFS_SWAP_BUTTONS"):c.index("#else", c.index("#ifdef CONFIG_PUFFS_SWAP_BUTTONS"))]
        self.assertIn("#define TALK_DOWN() buttons_pwr_down()", sw)
        self.assertIn("#define REST_DOWN() buttons_boot_down()", sw)
        self.assertIn("#define REST_DIV    1", sw)          # the talk button is read every 20 ms
        self.assertIn("bool raw = TALK_DOWN() || test_boot_down();", c)
        self.assertIn("bool pwr = REST_DOWN();", c)
        self.assertRegex(c, r"for \(int i = 0; i < 500 && TALK_DOWN\(\); i\+\+\)")   # the power-on press

    def test_rest_ignores_the_wake_press(self):
        m = (M / "main.c").read_text()
        i = m.index("case EV_BTN_PWR:")
        self.assertIn("if (!woke_screen && now_ms() > 6000)", m[i:i + 900])


if __name__ == "__main__":
    unittest.main()
