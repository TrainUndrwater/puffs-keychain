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


class EveryControllerRowWritten(unittest.TestCase):
    """Coordinator ask, 13 Dec 1:30 PM: sweep every window the flush and the margin painter send,
    in controller addresses (the CO5300 driver adds the gap and sends RASET y_start..y_end-1),
    and check no row 0..479 is left unwritten and none is written past the end."""
    GAP, LINES = 8, 24

    def raset(self, y1, y2_incl):   # LVGL area rows -> the driver's RASET pair
        return y1 + self.GAP, (y2_incl + 1 + self.GAP) - 1

    def test_full_frame_and_margins(self):
        written = [0] * 480
        # a full redraw in 24-line strips; board.c rounds every area to even start, odd end
        y = 0
        while y <= 465:
            y2 = min(y + self.LINES - 1, 465)
            a, b = self.raset(y & ~1, y2 | 1)
            self.assertLessEqual(b, 479)
            for r in range(a, b + 1): written[r] += 1
            y = y2 + 1
        # the margin painter: gap 0, 2-row windows where margin_src >= 0
        src = lambda addr: 0 if addr < self.GAP else 465 if addr >= self.GAP + 466 else -1
        for addr in range(0, 480, 2):
            if src(addr) >= 0:
                for r in (addr, addr + 1): written[r] += 1
        self.assertEqual([r for r in range(480) if not written[r]], [])
        self.assertEqual([r for r in range(480) if written[r] > 1], [])   # no overlap either

    def test_last_strip_is_ten_rows(self):
        self.assertEqual(self.raset(456, 465), (464, 473))   # 10 rows, not 11

    def test_partial_areas_stay_inside(self):
        for y1 in range(0, 466):
            for h in (1, 2, 5, 24):
                y2 = min(y1 + h - 1, 465)
                a, b = self.raset(y1 & ~1, y2 | 1)
                self.assertGreaterEqual(a, self.GAP)
                self.assertLessEqual(b, self.GAP + 465)


class RuntimeProbe(unittest.TestCase):
    """Coordinator ask, 13 Dec 1:34 PM: the margin probe switches on at run time
    (GET /api/perf?probe=1) so one photo names the rows without another flash."""

    def test_probe_slots(self):
        lib = MarginMath.lib
        want = {0: 0, 2: 1, 4: 2, 6: 3, 474: 4, 476: 5, 478: 6}
        for y in range(0, 480, 2):
            self.assertEqual(lib.margin_probe_slot(y), want.get(y, -1), y)
        self.assertEqual(lib.margin_probe_slot(-2), -1)
        self.assertEqual(lib.margin_probe_slot(480), -1)

    def test_every_margin_row_has_a_colour(self):
        lib = MarginMath.lib
        for y in range(0, 480, 2):
            self.assertEqual(lib.margin_probe_slot(y) >= 0, lib.margin_src(y, 8) >= 0, y)

    def test_wiring(self):
        board = (FW / "board.c").read_text()
        self.assertIn("void board_margin_probe(bool on)", board)
        self.assertIn("margin_probe_slot(y)", board)
        self.assertNotIn("#if CONFIG_PUFFS_MARGIN_PROBE\n        int k", board)   # runtime now
        sync = (FW / "sync.c").read_text()
        body = sync[sync.index("static esp_err_t h_perf"):]
        body = body[:body.index("\n}\n")]
        self.assertIn('"probe"', body)
        self.assertIn("board_margin_probe(", body)
        self.assertLess(body.index("authorized(req)"), body.index('"probe"'))   # behind the key
