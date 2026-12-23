"""Memory audit, 19 Dec 2026 (owner 2:36 PM: "Why is my memory too tight all of a sudden?"): the savings that
change nothing on the glass. docs/perf/memory-audit-12-19.md has the table."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i)]


class TickCarriesPsram(unittest.TestCase):
    def test_tick_line(self):
        m = (FW / "main.c").read_text()
        self.assertIn("ble %s psram %u pblk %u", m)
        self.assertIn("heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024", m)
        self.assertIn("char line[200];", m)


class SettingsWarmSkipsNotFails(unittest.TestCase):
    def test_format_by_largest_block(self):
        n = (FW / "nav.c").read_text()
        f = body(n, "static lv_color_format_t settings_warm_format(size_t blk)")
        self.assertIn("if (blk >= SETTINGS_WARM_FULL_KB * 1024) return LV_COLOR_FORMAT_RGB565;", f)
        self.assertIn("if (blk >= SETTINGS_WARM_L8_KB * 1024) return LV_COLOR_FORMAT_L8;", f)
        self.assertIn("return LV_COLOR_FORMAT_UNKNOWN;", f)
        w = body(n, "static void settings_warm(lv_timer_t *t)")
        self.assertIn('use_log("settings warm: skipped, PSRAM largest block %u KB"', w)
        self.assertIn("lv_snapshot_take(s_settings, cf);", w)
        self.assertLess(w.index("settings_warm_format(blk)"), w.index("lv_snapshot_take"))


class VoiceArcOnlyWhileListening(unittest.TestCase):
    def test_freed_when_hidden_made_when_shown(self):
        s = (FW / "sprites.c").read_text()
        t = body(s, "static void voice_tick(lv_timer_t *tm)")
        self.assertIn("if (!retracting && s_vo_buf) { heap_caps_free(s_vo_buf); s_vo_buf = NULL; s_vo_dsc.data = NULL; }", t)
        self.assertIn("s_vo_buf = heap_caps_calloc(1, VO_W * VO_H * 3, MALLOC_CAP_SPIRAM);", t)
        self.assertLess(t.index("heap_caps_calloc"), t.index("sprites_voice_render"))   # made before it is drawn into
        m = body(s, "static void voice_overlay_make(void)")
        self.assertNotIn("heap_caps_calloc", m)                                         # not at start any more
        self.assertNotIn("lv_image_set_src", m)                                         # no source till there is a picture


class CameraJpegReuse(unittest.TestCase):
    def test_one_decoder(self):
        c = (FW / "camplay.c").read_text()
        d = body(c, "static bool decode_locked(const uint8_t *in, int len, uint16_t *px, int side, int *got_side)\n{")
        self.assertIn("if (!s_dec && jpeg_dec_open(&cfg, &s_dec) != JPEG_ERR_OK) {", d)
        self.assertIn("if (!ok) { jpeg_dec_close(h); s_dec = NULL; }", d)   # closed only after a bad frame
        self.assertEqual(d.count("jpeg_dec_close"), 1)

    def test_idle_release(self):
        c = (FW / "camplay.c").read_text()
        r = body(c, "static void idle_release(void)")
        for s in ("jpeg_dec_close(s_dec); s_dec = NULL;", "heap_caps_free(s_jpg); s_jpg = NULL;", "heap_caps_free(s_blk); s_blk = NULL; s_blk_len = 0;"):
            self.assertIn(s, r)
        f = body(c, "void camplay_fetch(void)")
        self.assertIn("idle_release();", f[:60])   # the worker, which owns them
        self.assertIn("s_jpg_used = now_ms();", body(c, "static bool jpg_buf(void)", "\n"))

    def test_logic(self):
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "cam.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "cam_alert_logic.c")], check=True)
        f = ctypes.CDLL(str(so)).camplay_idle_release_due
        f.argtypes = [ctypes.c_bool, ctypes.c_longlong]
        f.restype = ctypes.c_bool
        self.assertFalse(f(False, 59999))
        self.assertTrue(f(False, 60000))
        self.assertFalse(f(True, 600000))   # never under a playing clip


if __name__ == "__main__":
    unittest.main()


class CameraCardStillOnlyWhileMessagesIsOut(unittest.TestCase):
    """The newest camera card's 242 KB still: decoded as Messages starts to open (or the Chat tile is pressed),
    given back when Messages hides, never kept for good (owner, 18 Dec: "Preloading must happen" still holds:
    it is asked for before Messages is visible)."""
    NAV = (FW / "nav.c").read_text()
    WATCH = (FW / "watch.c").read_text()

    def test_asked_before_messages_is_visible(self):
        a = body(self.NAV, "static void apply_sheet(int which, float v)")
        i = a.index("if (shown > 0 && was_hidden) {")
        self.assertIn("camcards_prefetch();", a[i:i + 260])
        self.assertLess(a.index("camcards_prefetch();"), a.index("lv_obj_remove_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN)"))
        self.assertIn("if (i == TILE_CHAT) lv_obj_add_event_cb(t, chat_tile_pressed_cb, LV_EVENT_PRESSED, NULL);", self.NAV)
        self.assertIn("watch_camera_prefetch(s_camcard_newest);", body(self.NAV, "static void camcards_prefetch(void)   // display lock held"))

    def test_given_back_when_hidden(self):
        self.assertIn("chat_backdrop(false); camcards_release(false); }", self.NAV)
        self.assertIn("if (all || !s_camcards[k].drawing) camcard_drop_px(k);", body(self.NAV, "static void camcards_release(bool all)   // display lock held"))

    def test_arrival_copies_only_while_open(self):
        self.assertIn("uint16_t *card = px && nav_chat_open() ? watch_camera_still(id) : NULL;", self.WATCH)
        self.assertIn("if (card || again || px) cam_px_stash(id, card, where);", self.WATCH)

    def test_measured(self):
        self.assertIn('use_log("camera card: still in %d ms after the ask, %s"', self.NAV)
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "cam.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "cam_alert_logic.c")], check=True)
        f = ctypes.CDLL(str(so)).camcard_ready_word
        f.argtypes = [ctypes.c_float, ctypes.c_bool]
        f.restype = ctypes.c_char_p
        self.assertEqual(f(0.0, True), b"ready before Messages showed")
        self.assertIn(b"dark", f(0.5, False))
        self.assertIn(b"dark", f(1.0, False))
