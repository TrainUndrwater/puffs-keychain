"""Music's volume screen (option D): the ring held or the side buttons stepping dim Music under black at 72 %,
drawn once into a lent face frame block (a flat dark layer when none is free), the ring white over it, the volume
large in the middle with the group's name under it; it fades 200 ms after a release and 1 s after the last button
press, gives the block back then, on a call or an alert, and when Music closes, and never changes a volume itself."""
import ctypes
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
M = (FW / "music.c").read_text()


def fn(sig):
    i = M.index(sig + "\n{") if sig + "\n{" in M else M.index(sig + "   //")
    return M[i:M.index("\n}\n", i)]


class Dim(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c"), "-lm"], check=True)
        cls.L = ctypes.CDLL(str(so))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def dim(self, colours, k):
        a = (ctypes.c_uint16 * len(colours))(*colours)
        b = (ctypes.c_uint16 * len(colours))()
        self.L.music_dim565_to(a, b, len(colours), k)
        return list(b), list(a)

    def test_black_at_72_percent_and_the_picture_kept(self):
        (w, r, g, bl), src = self.dim([0xFFFF, 0xF800, 0x07E0, 0x001F], 9)   # VG_K_DIM: 9/32 kept
        self.assertEqual((w >> 11, (w >> 5) & 63, w & 31), (8, 17, 8))
        self.assertEqual((r, g, bl), (8 << 11, 17 << 5, 8))
        self.assertEqual(src, [0xFFFF, 0xF800, 0x07E0, 0x001F])   # the lent block keeps Music as it was
        self.assertEqual(self.dim([0x1234, 0xBEEF], 32)[0], [0x1234, 0xBEEF])   # the fade's end: the page itself
        self.assertEqual(self.dim([0xFFFF], 0)[0], [0])
        self.assertIn("#define VG_DIM       72", M)
        self.assertIn("#define VG_K_DIM     ((100 - VG_DIM) * 32 + 50) / 100", M)

    def test_number_high_and_inside_the_ring(self):
        import math
        H = (FW / "music_logic.h").read_text()
        top = int(re.search(r"#define VG_NUM_Y_TOP (\d+)", H).group(1))
        r = 218 - 16 // 2 - 12   # the held ring's inner edge less NP_RING_CLEAR
        h = 113                  # the font's line height
        for hw in (85, 135, 185):   # "9%", "45%", "100%"
            cy = self.L.music_vg_num_y(hw, h)
            top_y = cy - (h + 1) // 2
            self.assertLessEqual(math.hypot(hw, 233 - top_y), r + 1, hw)   # its top corners inside
            self.assertGreaterEqual(cy, top)
        self.assertLessEqual(self.L.music_vg_num_y(135, 113), 150)   # two digits: high, the thumb's middle free
        self.assertIn("line_height = 113,", (FW / "inter_semibold_150_vol.c").read_text())


class Band(unittest.TestCase):   # 27 Dec: the ring was hard to hit, a press became a page swipe instead
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c"), "-lm"], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.music_ring_hit.restype = ctypes.c_bool

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_wide_band(self):
        L = self.L
        for r in (166, 190, 215, 232):   # from r ~164 out to the glass's edge, at the top and the sides
            self.assertTrue(L.music_ring_hit(233, 233 - r), r)
            self.assertTrue(L.music_ring_hit(233 - r, 233), r)
            self.assertTrue(L.music_ring_hit(233 + r, 233), r)
        self.assertFalse(L.music_ring_hit(233, 233 - 150))   # inside it: the cover, the title
        self.assertFalse(L.music_ring_hit(233, 445))         # the gap at the bottom: the page dots
        self.assertTrue(L.music_ring_hit(233 - 70, 122 - 70))   # the cover's top corner (no tap of its own): the ring

    def test_buttons_inside_the_band_keep_their_taps(self):
        b = fn("static bool ring_band(lv_point_t p)")
        self.assertIn("rg_own = rg && (sb_music_has(&s_bub, p.x, p.y)", M)   # only a turn: its tap and its hold stay its own
        for o in ("s_ctl_room", "s_np_prev", "s_np_play", "s_np_next", "s_prev", "s_play", "s_next",
                  "s_shuf", "s_rep"):
            self.assertIn(o, b)
        self.assertIn("if (hit(own[i], p, 6)) return false;", b)
        self.assertIn("ring_band(p);", M)
        self.assertNotIn("music_ring_hit(p.x, p.y) &&", M)

    def test_gestures_still_win_before_the_hold(self):
        H = (FW / "music_logic.h").read_text()
        self.assertIn("#define RING_HOLD_MS   300", H)   # unchanged on purpose
        self.assertIn('use_log("ring band: page swipe, %d deg off the ring, r %d, %d ms", rg_off, rg_r, rg_moved_ms);', M)
        self.assertIn('use_log("ring band: pull home, %d deg off the ring, r %d, %d ms", rg_off, rg_r, rg_moved_ms);', M)
        self.assertIn("rg_moved_ms = ms;", M)


class Screen(unittest.TestCase):
    def test_drawn_once_into_a_lent_block_or_flat(self):
        f = fn("static bool vg_shoot(void)")
        self.assertIn("if (bigbuf_fixed_free() <= 0) return false;", f)   # never a new full-size buffer
        self.assertIn("uint16_t *px = bigbuf_get(PAGE_W * 466 * 2, false);", f)
        self.assertIn("lv_snapshot_take_to_draw_buf(s_panel, LV_COLOR_FORMAT_RGB565, &db);", f)
        self.assertNotIn("dim", f[f.index("lv_snapshot_take"):])   # kept undimmed: the fade only changes the copy
        self.assertIn("hide(s_ring, true);", f)                             # the ring never in the picture
        self.assertIn("bigbuf_put(px);", f)                                 # a failed draw gives it back
        show = fn("static void vg_show(int v, bool held)")
        self.assertIn("if (!s_vg_px && !vg_shoot()) {   // the flat layer", show)
        self.assertIn("lv_obj_set_style_bg_color(s_vg, lv_color_hex(VG_FLAT), 0);", show)
        self.assertNotIn("transform_scale", show + f)
        self.assertNotIn("blur", (show + f).lower())

    def test_ring_over_the_dim_number_over_the_ring(self):
        b = fn("static void ring_build(lv_obj_t *pg)")
        self.assertLess(b.index("vg_build_under();"), b.index("s_ring = lv_obj_create("))
        self.assertLess(b.index("s_ring = lv_obj_create("), b.index("vg_build_over();"))
        self.assertIn("s_vg = lv_obj_create(lv_obj_get_parent(s_strip));", M)   # the panel, over the strip
        over = fn("static void vg_build_over(void)")
        self.assertIn("s_vg_num = label(p, &inter_semibold_150_vol, 0xFFFFFF, \"0%\");", over)
        self.assertIn("label(p, &inter_semibold_20, 0xFFFFFF, \"\")", over)
        self.assertIn("#define VG_NAME_OPA  153", M)   # 60 % white

    def test_hold_shows_release_fades_buttons_after_a_second(self):
        h = fn("static void ring_hold(bool on, int v)")
        self.assertIn("if (on) vg_show(v, true);", h)
        self.assertIn("else vg_hide();", h)
        self.assertIn("#define VG_FADE_MS   200", M)
        self.assertIn("vg_show(v, false);   // the dimmed screen and the big number, no knob", fn("static void btn_show(int v)"))
        self.assertIn("s_btn_timer = lv_timer_create(btn_settle, VG_BTN_MS, NULL);", M)
        self.assertIn("#define VG_BTN_MS    1000", M)
        self.assertIn("vg_hide();   // VG_BTN_MS after the last press", fn("static void btn_settle(lv_timer_t *t)"))
        self.assertNotIn("hide(s_btn_pill, false);", M)   # the old pill never shows: the screen replaces it
        done = fn("static void vg_anim_done(lv_anim_t *a)")
        self.assertIn("if (s_vg_dir < 0) vg_drop();", done)   # faded out: the block goes back
        self.assertIn('"volume screen: fade %s, %d frames in %d ms"', done)

    def test_fade_keeps_the_picture_opaque(self):   # the choppy fade (27 Dec): the pages were drawn under it
        f = fn("static void vg_fade(int dir)")
        self.assertIn("lv_anim_set_path_cb(&a, lv_anim_path_ease_out);", f)
        self.assertIn("lv_anim_set_exec_cb(&a, vg_anim_cb);", f)
        self.assertNotIn("image_opa", M[M.index("// ---- the volume screen"):M.index("static void ring_hold(bool on, int v)   //")])
        cover = fn("static void vg_cover_cb(lv_event_t *e)")
        self.assertIn("info->res = LV_COVER_RES_COVER;", cover)
        self.assertIn("music_dim565_to(src, d, w, s_vg_k);", fn("static void vg_draw_cb(lv_event_t *e)"))
        lv = fn("static void vg_level(int t)")
        self.assertIn("lv_obj_set_style_text_opa(s_vg_num", lv)   # the number and the name fade with it
        self.assertIn("lv_obj_set_style_text_opa(s_vg_name", lv)

    def test_logged_to_battery_log(self):   # one line a volume screen, one a swipe
        self.assertIn("if (s_vg_on) vg_log();", fn("static void vg_drop(void)"))
        self.assertIn('use_log("volume screen: %s %d ms, in %d frames %d ms, out %d frames %d ms, slide', M)
        self.assertIn("if (s_vg_on && s_vg_dir == 0) vg_frame(t);", fn("static void swipe_frames(lv_event_t *e)"))
        self.assertIn('BENCH_LOG("swipe: %d frames, every %d ms, slowest %d ms', M)

    def test_block_back_on_a_call_alert_or_close(self):
        self.assertIn("vg_drop();   // the volume screen's block back at once", fn("void music_hidden(void)"))
        t = M[M.index("void music_tick(void)"):]
        self.assertIn("if (s_vg_on && (!s_open || !nav_music_on_top())) {", t)
        self.assertIn("vg_drop();   // and the volume screen's block goes back at once", M)
        d = fn("static void vg_drop(void)")
        self.assertIn("bigbuf_put(s_vg_px);", d)

    def test_showing_it_changes_no_volume(self):
        for f in ("static void vg_show(int v, bool held)", "static void vg_hide(void)", "static void vg_drop(void)",
                  "static void vg_anim_cb(void *o, int32_t t)", "static bool vg_shoot(void)", "static void vg_level(int t)",
                  "static void vg_draw_cb(lv_event_t *e)", "static void vg_fade(int dir)"):
            body = fn(f)
            for bad in ("send_volume", "post_job", "s_d->now.volume =", "sd_"):
                self.assertNotIn(bad, body, (f, bad))

    def test_old_small_percent_gone(self):
        for gone in ("s_ring_dim", "s_ring_pct", "ring_pct_make"):
            self.assertNotIn(gone, M)

    def test_font_present(self):
        f = (FW / "inter_semibold_150_vol.c").read_text()
        self.assertIn("const lv_font_t inter_semibold_150_vol = {", f)
        self.assertIn(".range_start = 37, .range_length = 1", f)    # "%"
        self.assertIn(".range_start = 48, .range_length = 10", f)   # 0..9
        self.assertIn('"inter_semibold_150_vol.c"', (FW / "CMakeLists.txt").read_text())
        self.assertTrue((ROOT / "tools" / "make_volume_font.py").exists())


if __name__ == "__main__":
    unittest.main()
