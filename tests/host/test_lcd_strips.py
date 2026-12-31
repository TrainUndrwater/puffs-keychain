"""LVGL's draw strips (28 Dec: 48 -> 40 lines, ~15 KB of internal RAM back). One named height
(CONFIG_PUFFS_LCD_BUF_LINES in config/shipped.cfg), the buffer size and strip counts from lcd_strip_logic.h,
everything that follows the height reads it (no 48 left behind), and the boot log says what was taken."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
SHIPPED = (ROOT / "firmware" / "config" / "shipped.cfg").read_text()
B = (FW / "board.c").read_text()

DRIVER = r'''
#include "lcd_strip_logic.h"
unsigned long strip_bytes(int lines) { return lcd_strip_bytes(lines); }
unsigned long internal(int bufs, int lines) { return lcd_strips_internal(bufs, lines); }
int strips_for(int rows, int lines) { return lcd_strips_for(rows, lines); }
int w(void) { return LCD_W; }
'''


def lines():
    return int(re.search(r"^CONFIG_PUFFS_LCD_BUF_LINES=(\d+)$", SHIPPED, re.M).group(1))


class Strips(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(DRIVER)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-w", f"-I{FW}", "-o", str(d / "t.so"), str(d / "t.c")], check=True)
        cls.L = ctypes.CDLL(str(d / "t.so"))
        cls.L.strip_bytes.restype = cls.L.internal.restype = ctypes.c_ulong

    def test_the_shipped_height_is_40(self):
        self.assertEqual(lines(), 40)
        self.assertEqual(SHIPPED.count("CONFIG_PUFFS_LCD_BUF_LINES="), 1)

    def test_buffer_size(self):
        self.assertEqual(self.L.w(), 466)
        self.assertEqual(self.L.strip_bytes(40), 466 * 40 * 2)               # 37,280 bytes a strip
        self.assertEqual(self.L.internal(2, 40), 74560)                      # 72 KB for the two
        self.assertEqual(self.L.internal(2, 48) - self.L.internal(2, 40), 14912)   # ~15 KB back
        self.assertEqual(self.L.internal(2, 40) // 1024, 72)

    def test_strip_counts(self):
        self.assertEqual(self.L.strips_for(466, 40), 12)    # a whole frame: 12 strips (10 at 48)
        self.assertEqual(self.L.strips_for(466, 48), 10)
        self.assertEqual(self.L.strips_for(380, 40), 10)    # a 380 face: 10 (8 at 48)
        self.assertEqual(self.L.strips_for(80, 40), 2)      # the chat's scroll-end repaint: two strips
        self.assertEqual(self.L.strips_for(0, 40), 0)
        self.assertEqual(self.L.strips_for(1, 40), 1)

    def test_users_read_the_one_height(self):
        self.assertIn("fast.profile.buffer_height = CONFIG_PUFFS_LCD_BUF_LINES;", B)
        fw = (FW / "flushwatch.c").read_text()
        self.assertIn("#define ROT_BUF_BYTES lcd_strip_bytes(CONFIG_PUFFS_LCD_BUF_LINES)", fw)
        self.assertIn("#define CHAT_END_STRIP (2 * CONFIG_PUFFS_LCD_BUF_LINES)", (FW / "nav.c").read_text())
        self.assertIn("const int lines = CONFIG_PUFFS_LCD_BUF_LINES", (FW / "perf.c").read_text())

    def test_boot_log_says_the_buffers(self):
        self.assertIn('"lvgl: draw buffers %d x %dx%d (%u KB internal)", bufs, LCD_W, (int)fast.profile.buffer_height,', B)
        self.assertIn("lcd_strips_internal(bufs, (int)fast.profile.buffer_height) / 1024", B)
        # the turn buffer counts as the second strip when LVGL keeps one
        self.assertIn("int bufs = (fast.profile.require_double_buffer ? 2 : 1) + (rot_buf ? 1 : 0);", B)

    def test_kept_settings_guard_wants_40(self):
        self.assertIn('"CONFIG_PUFFS_LCD_BUF_LINES": ("40",', (ROOT / "tools" / "check_build_config.py").read_text())


if __name__ == "__main__":
    unittest.main()
