"""Bottom line (owner photo 13 Dec 11:21 AM; fbtrace showed LVGL's own rows clean): the controller
rows LVGL never writes are filled with a copy of the LVGL edge row next to them, not black."""
import ctypes, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class MarginMath(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "m.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "margin.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_gap_8(self):
        src = [self.lib.margin_src(a, 8) for a in range(480)]
        self.assertEqual(src[:8], [0] * 8)              # above LVGL's rows: row 0
        self.assertEqual(src[8:474], [-1] * 466)        # LVGL's own: untouched
        self.assertEqual(src[474:], [465] * 6)          # below: row 465
        self.assertEqual(self.lib.margin_src(-1, 8), -1)
        self.assertEqual(self.lib.margin_src(480, 8), -1)

    def test_gap_6_and_0(self):
        self.assertEqual([self.lib.margin_src(a, 6) for a in (5, 6, 471, 472)], [0, -1, -1, 465])
        self.assertEqual([self.lib.margin_src(a, 0) for a in (0, 465, 466, 479)], [-1, -1, 465, 465])

    def test_every_margin_pair_is_one_source(self):
        # written in 2-row windows: both rows of a pair take the same source
        for g in (0, 6, 8, 10):
            for a in range(0, 480, 2):
                self.assertEqual(self.lib.margin_src(a, g), self.lib.margin_src(a + 1, g), (g, a))

    def test_row_swapped_for_the_panel(self):
        src = (ctypes.c_uint16 * 3)(0x1234, 0xF800, 0x001F)
        dst = (ctypes.c_uint16 * 3)()
        self.lib.margin_row(dst, src, 3)
        self.assertEqual(list(dst), [0x3412, 0x00F8, 0x1F00])


class MarginWiring(unittest.TestCase):
    def test_board_uses_edge_rows(self):
        b = (FW / "board.c").read_text()
        self.assertIn("lv_display_add_event_cb(d, edge_flush_cb, LV_EVENT_FLUSH_START, NULL);", b)
        self.assertIn("const uint16_t *px = s_mbuf[src ? 1 : 0];", b)
        self.assertIn("esp_timer_get_time() - s_edge_at >= 100000", b)
        self.assertIn("void board_clear_margins(void) { margins_write(); }", b)
        self.assertNotIn("painted_light", b)   # no more black (or white) strip
        self.assertIn('"margin.c"', (FW / "CMakeLists.txt").read_text())
