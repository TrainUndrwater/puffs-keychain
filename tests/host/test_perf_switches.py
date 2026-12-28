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

    def test_te_pace_cannot_hang_the_display(self):
        self.assertIn("if (!last || phase >= 60000) {", B)   # no pulse for 60 ms: no hold
        self.assertIn("if (!s_te_first) return;", B)         # only a frame's first strip is held
        self.assertIn("for (int k = 0; k < period; k += TE_PACE_STEP_US)", (ROOT / "main/te_pace_logic.h").read_text())  # one period at most
        self.assertIn("#if defined(CONFIG_PUFFS_LCD_TE_WAIT) && CONFIG_PUFFS_LCD_TE_WAIT", B)


class PaceLogic(unittest.TestCase):
    """te_pace_logic.h compiled on the host: when a write may start without the scan crossing it."""
    @classmethod
    def setUpClass(cls):
        import subprocess, tempfile
        d = tempfile.mkdtemp()
        src = Path(d) / "t.c"
        src.write_text('#include <stdio.h>\n#include "te_pace_logic.h"\nint main(void){int n18=0,n40=0,n5=0;'
                       'for(int p=0;p<16667;p+=500){n18+=te_pace_safe(p,18000,0,465,466,12);n40+=te_pace_safe(p,40000,0,465,466,12);'
                       'n5+=te_pace_safe(p,5000,280,330,466,12);}'
                       'printf("%d %d %d %d %d %d %d %d", te_pace_safe(2000,29000,0,465,466,12), te_pace_safe(9000,29000,0,465,466,12),'
                       'n18, n40, te_pace_wait_us(9000,29000,0,465,466,12), te_pace_wait_us(9000,40000,0,465,466,12), n5,'
                       'te_pace_wait_us(2000,29000,0,465,466,12));return 0;}')
        subprocess.check_call(["cc", "-I", str(ROOT / "main"), "-o", str(Path(d) / "t"), str(src)])
        cls.out = [int(x) for x in subprocess.check_output([str(Path(d) / "t")]).split()]

    def test_a_29_ms_frame_is_safe_just_after_the_pulse_only(self):
        self.assertEqual(self.out[0], 1)
        self.assertEqual(self.out[1], 0)
        self.assertEqual(self.out[7], 0)          # already safe: no hold

    def test_a_fast_frame_is_rarely_held(self):
        self.assertGreaterEqual(self.out[2], 25)  # of 34 start times
        self.assertGreaterEqual(self.out[6], 20)

    def test_a_frame_too_slow_is_never_held(self):
        self.assertEqual(self.out[3], 0)
        self.assertEqual(self.out[5], 0)

    def test_the_hold_reaches_the_next_safe_start(self):
        self.assertTrue(0 < self.out[4] < 16667)


if __name__ == "__main__":
    unittest.main()
