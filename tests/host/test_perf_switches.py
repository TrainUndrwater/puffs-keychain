"""The perf experiments (one 48-line strip, the library's TE mode, our own TE wait) are
switches that stay off unless a cfg file turns them on, and each has its cfg file."""
import re, unittest
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2] / "firmware"
K = (ROOT / "main/Kconfig.projbuild").read_text()
B = (ROOT / "main/board.c").read_text()

class Switches(unittest.TestCase):
    def test_off_by_default(self):
        for name in ("PUFFS_LCD_BUF_SINGLE", "PUFFS_LCD_TE_WAIT"):
            m = re.search(r"config %s\n(.*?)(?=\n\s*config |\Z)" % name, K, re.S)
            self.assertIsNotNone(m, name)
            self.assertIn("default n", m.group(1), name)
        m = re.search(r"config PUFFS_LCD_TE_GPIO\n(.*?)(?=\n\s*config |\Z)", K, re.S)
        self.assertIn("default -1", m.group(1))
        self.assertNotIn("PUFFS_LCD_TE", (ROOT / "sdkconfig.defaults").read_text())

    def test_each_has_a_cfg_file(self):
        for f, line in (("perf-single-strip.cfg", "CONFIG_PUFFS_LCD_BUF_SINGLE=y"), ("perf-te-sync.cfg", "CONFIG_PUFFS_LCD_TE_GPIO=13"),
                        ("perf-te-wait.cfg", "CONFIG_PUFFS_LCD_TE_WAIT=y"), ("perf-120mhz.cfg", "CONFIG_SPIRAM_SPEED_120M=y")):
            self.assertIn(line, (ROOT / "config" / f).read_text(), f)

    def test_te_wait_cannot_hang_the_display(self):
        self.assertIn("xSemaphoreTake(s_te_sem, pdMS_TO_TICKS(20))", B)   # a missing pulse costs 20 ms at most
        self.assertIn("if (!s_te_first) return;", B)                      # only a frame's first strip waits
        self.assertIn("#if defined(CONFIG_PUFFS_LCD_TE_WAIT) && CONFIG_PUFFS_LCD_TE_WAIT", B)

if __name__ == "__main__":
    unittest.main()
