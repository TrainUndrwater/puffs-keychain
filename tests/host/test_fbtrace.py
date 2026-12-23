"""Red line / sliver hunt (sheets #36, #43, 13 Dec): a copy of what LVGL actually flushed, so a
mark on the glass can be told apart from one LVGL drew."""
import ctypes, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class FlushCopy(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "f.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-DFBTRACE_HOST", "-o", str(so), str(FW / "fbtrace.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def copy(self, x1, y1, x2, y2, val):
        w = x2 - x1 + 1
        src = (ctypes.c_uint16 * (w * (y2 - y1 + 1)))(*([val] * (w * (y2 - y1 + 1))))
        self.lib.fbtrace_copy(self.fb, ctypes.cast(src, ctypes.c_void_p), w * 2, x1, y1, x2, y2)

    def setUp(self):
        self.fb = (ctypes.c_uint16 * (466 * 466))()

    def test_area_lands_where_it_was_drawn(self):
        self.copy(100, 450, 189, 453, 0xF81F)
        self.assertEqual(self.fb[450 * 466 + 100], 0xF81F)
        self.assertEqual(self.fb[453 * 466 + 189], 0xF81F)
        self.assertEqual(self.fb[449 * 466 + 100], 0)
        self.assertEqual(self.fb[450 * 466 + 190], 0)

    def test_clipped_to_the_screen(self):
        self.copy(-4, 460, 470, 470, 0x1234)   # past every edge: no write outside the copy
        self.assertEqual(self.fb[465 * 466 + 0], 0x1234)
        self.assertEqual(self.fb[465 * 466 + 465], 0x1234)

    def test_wired(self):
        c = (FW / "fbtrace.c").read_text()
        self.assertIn("lv_display_add_event_cb(d, flush_cb, LV_EVENT_FLUSH_START, NULL);", c)
        self.assertIn("heap_caps_free(s_fb);", c)   # 434 KB only while on
        s = (FW / "sync.c").read_text()
        self.assertIn('query_value(req, "fb", fbq, sizeof(fbq))', s)
        n = (FW / "nav.c").read_text()
        self.assertIn('!strcmp(what, "fbtrace on")', n)


if __name__ == "__main__":
    unittest.main()


class BottomProbe(FlushCopy):
    """Bottom line hunt (owner photo, 13 Dec 11:21 AM): the brightness of rows 440..465 as LVGL
    flushed them, logged over serial, so a dark row in LVGL's frame is told from one on the glass."""
    def probe(self, x1, y1, x2, y2, rows):   # rows: one RGB565 value per row of the area
        w = x2 - x1 + 1
        px = []
        for v in rows:
            px += [v] * w
        src = (ctypes.c_uint16 * len(px))(*px)
        luma = (ctypes.c_uint8 * 26)(*([7] * 26))
        self.lib.fbtrace_probe_rows(luma, ctypes.cast(src, ctypes.c_void_p), w * 2, x1, y1, x2, y2)
        return list(luma)

    def test_last_strip(self):
        rows = [0xFFFF] * 10
        rows[2] = 0x0000          # a black row 458
        l = self.probe(0, 456, 465, 465, rows)
        self.assertEqual(l[:16], [7] * 16)        # rows 440..455 not in this area: untouched
        self.assertGreaterEqual(l[16], 248)
        self.assertEqual(l[18], 0)
        self.assertGreaterEqual(l[25], 248)

    def test_area_above_and_beside(self):
        self.assertEqual(self.probe(0, 400, 465, 439, [0xFFFF] * 40), [7] * 26)   # above the probe
        self.assertEqual(self.probe(0, 450, 100, 451, [0xFFFF] * 2), [7] * 26)    # left of the middle columns

    def test_logged_from_perf(self):
        m = (FW / "main.c").read_text()
        self.assertIn("fbtrace_probe_start();", m)
        self.assertIn("fbtrace_probe_log();", m)


class MarginProbe(unittest.TestCase):
    """Bottom line, 13 Dec: LVGL's rows 440..465 are clean (fbtrace), so the line is on the panel
    side. A one-off build paints the rows LVGL never writes a colour per 2-row pair, to name it."""
    def test_off_by_default_and_colours_named(self):
        k = (FW / "Kconfig.projbuild").read_text()
        b = (FW / "board.c").read_text()
        i = k.index("config PUFFS_MARGIN_PROBE")
        self.assertIn("default n", k[i:i + 400])
        self.assertIn("static const uint16_t pc[7] = { 0xF800, 0x07E0, 0x001F, 0xFFE0, 0xF81F, 0x07FF, 0xFC00 };", b)
        self.assertIn("int k = margin_probe_slot(y);", b)   # the pairs: margin.c (test_margin.RuntimeProbe)
        self.assertIn("static bool s_probe = true;", b)      # the build option turns it on from boot
        # the pair index for every margin address, as the Kconfig help names them
        k_of = lambda y: y // 2 if y < 8 else 4 + (y - 474) // 2 if y >= 474 else -1
        self.assertEqual([k_of(y) for y in (0, 2, 4, 6, 474, 476, 478)], [0, 1, 2, 3, 4, 5, 6])


class EdgeRedrawLog(unittest.TestCase):
    """13 Dec trace: 0,0-1,33 redrawn ~40 times a second on Music. A one-off build names the objects
    under it, once a second; off by default."""
    def test_off_by_default_and_filtered(self):
        k = (FW / "Kconfig.projbuild").read_text()
        i = k.index("config PUFFS_EDGE_REDRAW_LOG")
        self.assertIn("default n", k[i:i + 300])
        c = (FW / "fbtrace.c").read_text()
        self.assertIn("if (!a || a->x2 > 1) return;", c)
        self.assertIn("if (now - last < 1000000) return;", c)
        self.assertIn("r.x2 - r.x1 < 466 && (r.x1 < 0 || r.x2 < 40)", c)
        self.assertIn("lv_display_add_event_cb(lv_display_get_default(), edge_cb, LV_EVENT_INVALIDATE_AREA, NULL);", c)


class DrawerPill(unittest.TestCase):
    """Drawer pill (owner photo 13 Dec 2:22 PM: a piece of the Music icon at rows ~428-440 under black).
    The drawer already scrolls the whole screen (0..465); at scroll end it logs what LVGL last sent for
    rows 420..465 and redraws the drawer once, as chat does."""
    def test_rgb_probe(self):
        import ctypes, subprocess, tempfile
        so = Path(tempfile.mkdtemp()) / "fb.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-DFBTRACE_HOST", "-o", str(so), str(FW / "fbtrace.c")], check=True)
        lib = ctypes.CDLL(str(so))
        w, h = 466, 46
        src = (ctypes.c_uint16 * (w * h))(*([0xF8A9] * (w * h)))   # Music's pink, rows 420..465
        rgb = (ctypes.c_uint16 * 46)()
        lib.fbtrace_probe_rgb(rgb, ctypes.cast(src, ctypes.c_void_p), w * 2, 0, 420, 465, 465)
        self.assertEqual(list(rgb), [0xF8A9] * 46)

    def test_scroll_end(self):
        n = (FW / "nav.c").read_text()
        self.assertIn("lv_obj_add_event_cb(s_apps_grid, apps_scroll_end_cb, LV_EVENT_SCROLL_END, NULL);", n)
        cb = n[n.index("static void apps_scroll_end_cb"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn('fbtrace_rgb_log("drawer scroll end");', cb)
        self.assertIn("lv_obj_invalidate(s_apps);", cb)

    def test_full_screen_scrollers(self):
        n = (FW / "nav.c").read_text()
        self.assertIn("lv_obj_set_size(s_apps_grid, 466, 466 - APPS_CLIP);", n)
        self.assertIn("#define CHAT_LIST_H  466", n)


class ChatScrollEndColours(unittest.TestCase):
    """Owner, 16 Dec 9:52: chat's bottom strip stale again; the colours before and after the repaint go to the log."""
    def test_logged(self):
        nav = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()
        self.assertIn('fbtrace_rgb_log("chat scroll end, before the repaint");', nav)
        self.assertIn('fbtrace_rgb_log("chat scroll end, after the repaint");', nav)
        self.assertIn("lv_timer_create(chat_after_repaint, 150, NULL);", nav)
        self.assertIn("bool log = finger && lv_tick_elaps(said) >= 1000;", nav)   # not every scripted step (22 Dec: a finger's scroll only)


class BottomWindowsLogged(unittest.TestCase):
    """Bottom-strip hunt, 16 Dec: the panel windows reaching rows 440-465 go to the log at chat scroll end."""
    def test_logged(self):
        fw = Path(__file__).resolve().parents[2] / "firmware" / "main"
        self.assertIn('flushwatch_bottom_log("chat scroll end");', (fw / "nav.c").read_text())
        self.assertIn("if (lvgl && y2 > 440) s_bot[s_bot_n++ & 7]", (fw / "flushwatch.c").read_text())
