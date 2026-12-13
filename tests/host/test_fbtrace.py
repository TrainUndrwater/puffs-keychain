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
