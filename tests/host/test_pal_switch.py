"""Sheet #35 (12 Dec): choosing a pal of another size must not restart the keychain, and a pal
whose picture failed (PSRAM short) must not stay a name in a circle."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
S = (FW / "sprites.c").read_text()
N = (FW / "nav.c").read_text()


def body(src, head):
    t = src[src.index(head):]
    return t[:t.index("\n}\n")]


class NoRestart(unittest.TestCase):
    def test_set_pal_asks_the_player(self):
        b = body(S, "static bool set_pal(const char *pal, bool save, const sprite_hdr_t *known)")
        self.assertNotIn("esp_restart", b)
        self.assertIn("s_resize_w = h.w;", b)
        # the size is asked for before the reopen, so no frame of the new pal is read at the old size
        self.assertLess(b.index("s_resize_w = h.w;"), b.index("s_reopen = true;"))

    def test_player_resizes_first(self):
        b = body(S, "static void player_task(void *arg)")
        loop = b[b.index("for (;;) {"):]
        self.assertLess(loop.index("if (s_resize_w)"), loop.index("if (s_close_req)"))
        self.assertIn("resize_buffers(nw, nh)", loop)
        self.assertIn("frame_bytes = (size_t)s_w * s_h * 2;", loop)
        # a restart only when the new size has no room even with the old freed
        r = loop[loop.index("if (s_resize_w)"):loop.index("if (s_close_req)")]
        self.assertIn("bool sized = resize_buffers(nw, nh);", r)

    def test_resize_frees_everything_sized_to_the_old_pal(self):
        b = body(S, "static bool resize_buffers(int nw, int nh)\n{")
        for s in ("lv_image_set_src(s_img, NULL);", "idle_cache_drop();", "bigbuf_put(s_buf[i]);",
                  "heap_caps_free(s_span[i]);", "heap_caps_free(s_talk_still[i]);",
                  "s_talk_still_dir[0] = 0;", "lv_obj_set_size(s_img, s_w, s_h);",
                  "pal_place();"):
            self.assertIn(s, b)
        self.assertIn("if (s_h == 380 || (s_w == 466 && s_h < 466)) lv_obj_align(s_img, LV_ALIGN_BOTTOM_MID, pal_dx(), pal_dy());", S)
        # frees come before the new frames are taken
        self.assertLess(b.index("bigbuf_put(s_buf[i]);"), b.index("bigbuf_face_get((size_t)nw * nh * 2, true, true)"))
        # the picture lets go of the old buffers under the display lock before they're freed
        self.assertLess(b.index("lv_image_set_src(s_img, NULL);"), b.index("bigbuf_put(s_buf[i]);"))


class PickerRetries(unittest.TestCase):
    def test_failed_picture_is_asked_again(self):
        b = body(N, "static void pal_prep_task(void *arg)")
        self.assertNotIn("s_pal_tried[job.i] = true;", b)
        self.assertIn("s_pal_tried[job.i] = any;", b)


import ctypes, subprocess, tempfile


class TapToPick(unittest.TestCase):
    """13 Dec: the middle pal is the button. A swipe browses and never picks; a tap
    on a side pal brings it to the middle first."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "p.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "pals_logic.c")], check=True)
        cls.tap = ctypes.CDLL(str(so)).pals_tap_action

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_swipe_never_picks(self):
        for moved in (24, 40, 120, -24, -90):
            for x in (233, 120, 400):
                self.assertEqual(self.tap(moved, x, 224), 2, (moved, x))

    def test_middle_tap_picks(self):
        for moved in (0, 5, -12, 23):
            self.assertEqual(self.tap(moved, 233, 224), 0)
            self.assertEqual(self.tap(moved, 233 + 135, 115), 0)   # the 270 px pal's top-right corner (19 Dec)

    def test_side_tap_centres_first(self):
        self.assertEqual(self.tap(0, 440, 224), 1)
        self.assertEqual(self.tap(3, 30, 224), -1)

    def test_wired_in(self):
        sw = body(N, "static void pals_swipe_cb(lv_event_t *e)")
        self.assertIn("pals_tap_action(dx, p0.x, p0.y)", sw)
        self.assertIn("if (tap == 1 || tap == -1) { s_pal_go = tap; ui_micro_tap(); }", sw)
        # only a tap on the middle pal picks
        self.assertEqual(sw.count("pals_choose_cb(NULL)"), 1)
        self.assertLess(sw.index("if (tap == 0)"), sw.index("pals_choose_cb(NULL)"))
        self.assertNotIn("s_pal_btn", N)
        pick = body(N, "static void pals_choose_cb(lv_event_t *e)\n{")
        self.assertIn("go(s_home, LV_SCR_LOAD_ANIM_NONE);", pick)   # the current pal: home
        self.assertIn('"Picked"', pick)
        self.assertIn("PAL_PICK_GREEN", pick)

    def test_retired_hidden(self):
        # hidden pals sit in puffs/sprites-retired/, outside the scanned folder; no name list in the
        # firmware, so a new face can take an old name back (27 Dec: Pip, Juniper)
        self.assertNotIn("RETIRED_DIR", N)
        self.assertNotIn("pal_retired", N)
        scan = body(N, "static void pals_scan(void)")
        self.assertIn('opendir("/sdcard/puffs/sprites")', scan)
        self.assertNotIn("sprites-retired", scan)

if __name__ == "__main__":
    unittest.main()


class AlwaysThePal(unittest.TestCase):
    """13 Dec: the pal's own picture always shows in the picker, never a grey circle with
    its name. Every pal's small picture is made after boot and kept; a slot shows it scaled until
    its real size is ready."""
    def test_thumbs_kept_and_made_after_boot(self):
        self.assertIn("#define PAL_THUMB 80", N)
        self.assertIn("lv_timer_set_repeat_count(lv_timer_create(pal_thumbs_boot, 20000, NULL), 1);", N)
        o = body(N, "static void pals_up(void)\n{")
        self.assertIn("pal_thumbs_request();", o)
        c = body(N, "static void pals_closed(void)\n{")
        self.assertNotIn("s_thumb", c)   # kept when the picker closes

    def test_circle_only_without_any_picture(self):
        b = body(N, "static void slot_set(int k, int i, int step)")
        # own size first, then another size, then the small picture; the circle last
        own = b.index("s_pal_px[i][step] ? &s_pal_dsc[i][step] : NULL")
        other = b.index("if (j >= 0 && j < PAL_STEPS && s_pal_px[i][j]) d = &s_pal_dsc[i][j];")   # the nearest made size (27 Dec)
        thumb = b.index("if (!d && thumb_ok(i)) d = &s_thumb_dsc[i];")
        circle = b.index("lv_obj_remove_flag(s_pal_none[k], LV_OBJ_FLAG_HIDDEN);")
        self.assertLess(own, other)
        self.assertLess(other, thumb)
        self.assertLess(thumb, circle)
        self.assertIn("s_slot_scale[k] = (int)(n * 256 / (int)d->header.w);", b)

    def test_better_picture_replaces_a_stand_in(self):
        r = body(N, "static void pal_slots_refresh(void)\n{")
        self.assertIn("if (!s_slot_real[k]) slot_set(", r)
        t = body(N, "static void pal_prep_task(void *arg)")
        self.assertIn("if (job.thumb) {", t)
        self.assertEqual(t.count("pal_slots_refresh();"), 3)   # small picture, the big one early, the rest

    def test_queue_has_room_for_every_small_picture(self):
        self.assertIn("xQueueCreate(2 * PALS_MAX, sizeof(pal_job_t))", N)

    def test_new_pals_stay_visible(self):
        # new pals reuse old names (pip, juniper): nothing in the scan hides a name
        scan = body(N, "static void pals_scan(void)")
        self.assertIn("if (!sprites_pal_present(e->d_name)) continue;", scan)
        self.assertNotIn("KNOWN_DIR", N)   # 27 Dec: no built-in names table; every face is the card's

class NeverRestarts(unittest.TestCase):
    """Two crashes on battery, 13 Dec (no crash dump: a deliberate restart): a pal
    switch with too little PSRAM restarted the keychain. Now it is refused up front, or falls back
    to the pal it was; it never restarts."""

    @classmethod
    def setUpClass(cls):
        import ctypes, subprocess, tempfile
        d = Path(tempfile.mkdtemp())
        so = d / "pals.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "pals_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.pals_switch_fits.argtypes = [ctypes.c_size_t, ctypes.c_size_t, ctypes.c_int, ctypes.c_int]
        cls.lib.pals_switch_fits.restype = ctypes.c_bool

    def test_fit_rule(self):
        KB = 1024
        fits = self.lib.pals_switch_fits
        need = 466 * 380 * 4   # a bust pal's two frames, ~692 KB
        own = 300 * 300 * 4    # the current pal's two frames
        self.assertTrue(fits(need + 300 * KB - own, own, 466, 380))
        self.assertFalse(fits(need + 300 * KB - own - 1, own, 466, 380))
        self.assertFalse(fits(200 * KB, own, 466, 380))   # the beta's low point mid-reply

    def test_no_restart_anywhere_in_the_switch(self):
        b = body(S, "static void player_task(void *arg)")
        r = b[b.index("if (s_resize_w)"):b.index("if (s_close_req)")]
        self.assertNotIn("esp_restart", r)
        self.assertIn("strlcpy(s_pal, s_prev_pal, sizeof(s_pal));", r)   # back to the pal it was
        self.assertIn("resize_buffers(s_prev_w, s_prev_h)", r)
        self.assertIn("storage_event(", r)                                # and it's in events.log
        self.assertNotIn("nvs_", r)                                      # no flash write from a PSRAM stack
        self.assertNotIn("esp_restart", body(S, "static bool set_pal(const char *pal, bool save, const sprite_hdr_t *known)"))

    def test_refused_up_front(self):
        b = body(S, "static bool set_pal(const char *pal, bool save, const sprite_hdr_t *known)")
        self.assertIn("if (resize && !sprites_size_fits(h.w, h.h))", b)
        refuse = b[b.index("if (resize && !sprites_size_fits(h.w, h.h))"):]
        refuse = refuse[:refuse.index("return false;")]
        self.assertNotIn("strlcpy(s_pal", refuse)   # nothing switched before the refusal
        self.assertLess(b.index("return false;\n    }\n    if (resize)"), b.index("strlcpy(s_pal, pal"))
        f = body(S, "bool sprites_size_fits(int w, int h)")
        self.assertIn("pals_switch_fits(heap_caps_get_free_size(MALLOC_CAP_SPIRAM), own, w, h)", f)

    def test_picker_makes_room_then_stays_on_refusal(self):
        b = body(N, "static void pal_pick_home(lv_timer_t *t)")
        self.assertLess(b.index("!sprites_pal_fits(PAL_DIR[i])"), b.index("music_drop_pictures();"))
        self.assertLess(b.index("music_drop_pictures();"), b.index("sprites_set_pal(PAL_DIR[i])"))
        # refused: the picker is drawn again for the current pal (its tick), not home
        other = b[b.index("} else {"):]
        self.assertIn("pals_show();", other)
        self.assertNotIn("go(s_home", other)
        self.assertIn("s_pal_picking = false;", b)
        tick = body(N, "static void pals_show(void)") if "static void pals_show(void)" in N else ""
        if tick:
            self.assertIn("if (current) lv_obj_remove_flag(s_pal_check, LV_OBJ_FLAG_HIDDEN);", N)


class SharpAtOnce(unittest.TestCase):
    """16 Dec: pals 'very pixelated' when the picker opens, then sharp. Each pal's
    biggest picture is made first and shown at once (scaled down, it's sharp in every slot), instead of
    the 80 px small picture scaled up to 300 until all four sizes are made."""
    def test_biggest_first(self):
        t = body(N, "static void pal_prep_task(void *arg)")
        i_big = t.index("px[PAL_STEPS - 1] = scale_still_ex(full, side, side, PAL_BIG, 256, false);")
        i_rest = t.index("for (int k = 0; full && k < PAL_STEPS - 1; k++) {")
        self.assertLess(i_big, i_rest)
        self.assertLess(t.index("if (early) {"), i_rest)       # shown before the others are made
        self.assertIn("px[PAL_STEPS - 1] = NULL;   // the slot owns it now", t)   # never freed twice

    def test_middle_first(self):
        b = body(N, "static void pals_show(void)")
        self.assertLess(b.index("pal_still_sized(s_pal_i, 0);"), b.index("for (int k = 0; k < 3; k++) {"))


class MiddlePalMoves(unittest.TestCase):
    """17 Dec: the middle face is animated.. The still shows first; a moment later the sprite
    player plays that pal's idle row into the switcher with home's own two frame buffers (no new PSRAM),
    and a touch, a pick, a panel drag or closing puts the still back."""
    def test_wired(self):
        nav = (FW / "nav.c").read_text()
        spr = (FW / "sprites.c").read_text()
        for n in ("#define PAL_LIVE_MS 150", "sprites_guest(PAL_DIR[s_pal_i], s_pal_live_img, pal_live_first);",
                  "sprites_guest(NULL, NULL, NULL);", "pal_live_arm();   // the middle pal moves a moment later",
                  "pal_live_stop();   // the still back before anything moves", "pal_live_stop();   // the pick's bounce scales the still",
                  ".landed = pals_landed, .leaving = pal_live_stop, .closed = pals_closed, .freed = pals_freed }", "if (closing) app_leaving(o);", "s_pals_up = true;            // home is covered now\n    pal_live_arm();",
                  "still_crop((const uint16_t *)d->data, d->header.w, d->header.h, &ox, &oy, &side);"):
            self.assertIn(n, nav, n)
        closed = nav.split("static void pals_closed(void)\n{")[1].split("\n}\n")[0]
        self.assertIn("pal_live_stop();", closed)
        guest = spr.split("// ---- the switcher's middle pal")[1].split("// listening on home")[0]
        self.assertNotIn("malloc((size_t)s_w * s_h * 2, ", guest)   # no new frame buffers
        for n in ("((g_h.w != s_w || g_h.h != s_h) && !(any && guest_fits(&g_h)))", "if (s_guest_gen == g_gen && s_guest_img && !still) {", "guest_show(slot, first);",   # (27 Dec: its changed box, TE-paced)
                  "g_own_back = true;"):
            self.assertIn(n, guest, n)
        self.assertIn("if ((s_paused || held()) && !listen_anim && !g_own_back && !s_rebuilt_show && !s_face_new && !face_pending) {", spr)
