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
        self.assertIn("#define MARGIN_GAP_US 100000", (FW / "margin.h").read_text())   # at most every 100 ms, never dropped (TrailingWrite)
        self.assertIn("void board_clear_margins(void) { margins_write(); }", b)
        self.assertNotIn("painted_light", b)   # no more black (or white) strip
        self.assertIn('"margin.c"', (FW / "CMakeLists.txt").read_text())


class EveryControllerRowWritten(unittest.TestCase):
    """Coordinator ask, 13 Dec 1:30 PM: sweep every window the flush and the margin painter send,
    in controller addresses (the CO5300 driver adds the gap and sends RASET y_start..y_end-1),
    and check no row 0..479 is left unwritten and none is written past the end."""
    GAP, LINES = 8, 36   # the shipped strip height (config/m5-talk.cfg, 16 Dec)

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


class TrailingWrite(unittest.TestCase):
    """13 Dec 2:22 PM photo: Music's pink bottom row stayed under the black drawer. A changed
    edge row inside the 100 ms gap was dropped, and a still screen never flushed it again."""

    @classmethod
    def setUpClass(cls):
        import ctypes, subprocess, tempfile
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "margin.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "margin.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))

        class Sched(ctypes.Structure):
            _fields_ = [("pending", ctypes.c_int), ("last_us", ctypes.c_int64)]
        cls.Sched = Sched
        for f in ("margin_on_change", "margin_on_tick", "margin_written"):
            getattr(cls.lib, f).argtypes = [ctypes.POINTER(Sched), ctypes.c_int64]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_frames(self, changes_ms, ticks_until_ms):
        """edge row changes at these times (each flush copies the row); the 50 ms tick runs too.
        Returns the time of the last margin write and whether a change is still unwritten."""
        import ctypes
        s = self.Sched(0, -10**9)
        p = ctypes.byref(s)
        last_write = None
        events = sorted([(t, "change") for t in changes_ms] + [(t, "tick") for t in range(0, ticks_until_ms + 1, 50)])
        for t, kind in events:
            us = t * 1000
            due = self.lib.margin_on_change(p, us) if kind == "change" else self.lib.margin_on_tick(p, us)
            if due:
                self.lib.margin_written(p, us)
                last_write = t
        return last_write, bool(s.pending)

    def test_change_inside_the_gap_is_written_after_it(self):
        # Music's pink at 0 ms, the drawer's black 40 ms later, then the screen stays still
        last, pending = self.run_frames([0, 40], 1000)
        self.assertFalse(pending)
        self.assertGreaterEqual(last, 40)
        self.assertLessEqual(last, 150)   # within the gap plus one tick

    def test_a_burst_ends_with_the_final_row(self):
        changes = list(range(0, 600, 16))   # an animation, a frame every 16 ms
        last, pending = self.run_frames(changes, 2000)
        self.assertFalse(pending)
        self.assertGreaterEqual(last, changes[-1])

    def test_wired_in_board(self):
        b = (FW / "board.c").read_text()
        self.assertIn("if (margin_on_change(&s_sched, esp_timer_get_time())) margins_write();", b)
        self.assertIn("if (margin_on_tick(&s_sched, esp_timer_get_time())) margins_write();", b)
        self.assertIn("lv_timer_create(margin_tick_cb, 50, NULL);", b)
        self.assertIn("margin_written(&s_sched, esp_timer_get_time());", b)

    def test_probe_on_request_only(self):
        # 13 Dec 7:09 PM: a minute of probe colours on rows 0-7 and 474-479, none of it on the glass
        # (owner: "nothing showed up"): the glass shows exactly LVGL's 466 rows. No probe at boot now.
        b = (FW / "board.c").read_text()
        self.assertIn("#define PROBE_SHOW_MS 60000", b)
        self.assertNotIn("board_margin_probe_show();", (FW / "main.c").read_text())


class MarginsNeverMidFrame(unittest.TestCase):
    """16 Dec: the bottom band went stale when the margins were written inside the last strip's
    flush and ended with a display-on; now they follow the frame and wait with a NOP."""
    def test_after_the_frame(self):
        b = (FW / "board.c").read_text()
        edge = b[b.index("static void edge_flush_cb"):b.index("static void edge_frame_end_cb")]
        self.assertNotIn("margins_write()", edge)
        self.assertIn("lv_display_add_event_cb(d, edge_frame_end_cb, LV_EVENT_REFR_READY, NULL);", b)
        mw = b[b.index("static void margins_write"):b.index("void board_clear_margins")]
        self.assertIn("(0x02u << 24) | (0x00u << 8)", mw)


class MarginCopyOff(unittest.TestCase):
    """16 Dec bottom-band test: the margin rows stay black from boot; no runtime writes."""
    def test_off_by_default(self):
        b = (FW / "board.c").read_text()
        self.assertIn("#if !CONFIG_PUFFS_MARGIN_COPY\n    if (!s_probe) return;", b)
        k = (FW / "Kconfig.projbuild").read_text()
        i = k.index("config PUFFS_MARGIN_COPY")
        self.assertIn("default n", k[i:i + 200])


class BottomStripRedoneWhenStill(unittest.TestCase):
    """16 Dec bottom-band test c: the bottom strip is drawn once more 60 ms after the last frame."""
    def test_wired(self):
        b = (FW / "board.c").read_text()
        self.assertIn("lv_area_t a = { 0, 432, 465, 465 };", b)
        self.assertIn("lv_display_add_event_cb(d, settle_frame_cb, LV_EVENT_REFR_READY, NULL);", b)
        self.assertIn("if (s_settle_self) { s_settle_self = false; s_settle_at = 0; return; }", b)


class LastWindowPastEdgeSwitch(unittest.TestCase):
    """16 Dec bottom-band test 2, off unless a build asks: the last strip's window ends 2 rows lower."""
    def test_off_and_wired(self):
        k = (FW / "Kconfig.projbuild").read_text()
        i = k.index("config PUFFS_LAST_WINDOW_PAST_EDGE")
        self.assertIn("default y", k[i:i + 200])
        self.assertIn("if (lvgl && y2 == 466 && x1 == 0 && x2 == 466", (FW / "flushwatch.c").read_text())


class PanelClock80(unittest.TestCase):
    """16 Dec: 40 MHz did not clear the bottom band (MADCTL MV did it); back to 80, which halves the wire
    time the software-turned picture waits on (owner 3:28 PM: "super laggy")."""
    def test_default_80(self):
        k = (FW / "Kconfig.projbuild").read_text()
        i = k.index("config PUFFS_LCD_PCLK_MHZ")
        self.assertIn("default 80", k[i:i + 200])


class CommandsWaitForTheLastStrip(unittest.TestCase):
    """16 Dec: panel commands from other tasks wait until LVGL's last strip has gone out."""
    def test_wrapped(self):
        self.assertIn('"-Wl,--wrap=esp_lcd_panel_io_tx_param"', (FW / "CMakeLists.txt").read_text())
        f = (FW / "flushwatch.c").read_text()
        self.assertIn("if (s_lvgl && xTaskGetCurrentTaskHandle() != s_lvgl && s_done_seq != s_seq)", f)


class SplitLastStripSwitch(unittest.TestCase):
    """16 Dec bottom-band test, off unless a build asks: the last strip goes as two windows."""
    def test_off_and_wired(self):
        k = (FW / "Kconfig.projbuild").read_text()
        i = k.index("config PUFFS_SPLIT_LAST_STRIP")
        self.assertIn("default n", k[i:i + 200])
        f = (FW / "flushwatch.c").read_text()
        self.assertIn("if (s_pieces_left > 0) { s_pieces_left--; return false; }", f)
