"""mem_rescue says what kind of memory failed (28 Dec 19:40:48: 103 failed 8192 B asks, all internal, as a call
started; the line read as a PSRAM rescue): the last failed ask's kind and a count per kind since the last line."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class Kinds(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "mr.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(FW / "mem_rescue_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.mem_fail_kind.argtypes = [ctypes.c_bool] * 3
        cls.lib.mem_fail_name.restype = ctypes.c_char_p

    def name(self, dma, spiram, internal):
        return self.lib.mem_fail_name(self.lib.mem_fail_kind(dma, spiram, internal)).decode()

    def test_kinds(self):
        self.assertEqual(self.name(True, False, True), "dma")        # the face's card buffer: DMA | INTERNAL
        self.assertEqual(self.name(False, False, True), "internal")  # the call's 8192 B asks
        self.assertEqual(self.name(False, True, False), "psram")
        self.assertEqual(self.name(False, False, False), "any")      # a plain malloc's default caps
        self.assertEqual(self.lib.mem_fail_name(9).decode(), "?")

    def test_wired(self):
        c = (FW / "mem_rescue.c").read_text()
        cb = c[c.index("static void failed_cb("):c.index("\n}\n", c.index("static void failed_cb("))]
        self.assertIn("mem_fail_kind(caps & MALLOC_CAP_DMA, caps & MALLOC_CAP_SPIRAM, caps & MALLOC_CAP_INTERNAL)", cb)
        self.assertIn("atomic_fetch_add(&s_kind_n[k], 1);", cb)
        self.assertNotIn("use_log", cb)   # still only counts, the free and the wake inside the failing allocation
        self.assertIn('use_log("psram rescue: last failed ask %s; since last line internal %u psram %u dma %u any %u;', c)
        self.assertIn("kn[i] = atomic_exchange(&s_kind_n[i], 0);", c)   # per kind since the last line

    def test_an_ask_that_can_never_fit_frees_nothing(self):   # 29 Dec: a screenshot's 434315 B from internal memory
        h = self.lib.mem_fail_hopeless
        h.argtypes, h.restype = [ctypes.c_int, ctypes.c_size_t, ctypes.c_size_t], ctypes.c_bool
        self.assertTrue(h(0, 434315, 320 * 1024))
        self.assertFalse(h(0, 8192, 320 * 1024))
        self.assertFalse(h(1, 434315, 320 * 1024))     # PSRAM: as before
        c = (FW / "mem_rescue.c").read_text()
        cb = c[c.index("static void failed_cb("):]
        self.assertLess(cb.index("if (mem_fail_hopeless(k, size, s_internal_all)) return;"), cb.index("atomic_exchange(&s_res, NULL)"))

    def test_screenshots_go_in_strips_with_the_face_held(self):
        s = (FW / "sync.c").read_text()
        a = s[s.index("static esp_err_t h_screen("):]
        a = a[:a.index("\n}\n")]
        self.assertNotIn("lv_draw_buf_create(w, h,", s)
        self.assertEqual(a.count("sprites_hold(SPRITES_HOLD_SHOT, true);"), 2)
        self.assertLess(a.rindex("shot_strip_lvgl("), a.index("sprites_hold(SPRITES_HOLD_SHOT, false);"))

    def test_a_card_takes_the_waiting_blocks_first(self):
        p = (FW / "home_picker.c").read_text()
        self.assertIn("< n) bigbuf_trim_all();", p)
        self.assertEqual(p.count("card_px()"), 2)


if __name__ == "__main__":
    unittest.main()
