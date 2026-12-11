"""Music app (Sonos, owner 11 Dec 7:36): source guards for how it's reached, how the
finger works on it (pages sideways; up is always the drawer, down always the chat),
the one-minute close, waking to Now playing, and its pictures going back to PSRAM."""
import ctypes
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware/main"
MUSIC = (FW / "music.c").read_text()
NAV = (FW / "nav.c").read_text()
MAIN = (FW / "main.c").read_text()


def body(src, start):
    i = src.index(start)
    return src[i:src.index("\n}\n", i)]


class Drawer(unittest.TestCase):
    def test_icon_after_watching(self):
        w = NAV.index('&icon_watch, "Watching")')
        m = NAV.index('&icon_music, "Music")')
        self.assertLess(w, m)
        self.assertIn("icon_tile(TILE_MUSIC, APPS_COL(1), APPS_ROW(1)", NAV)
        self.assertIn('"icon_music.c"', (FW / "CMakeLists.txt").read_text())

    def test_tile_opens_music(self):
        self.assertIn("case TILE_MUSIC: music_open_panel(); break;", NAV)

    def test_statics_in_psram(self):
        self.assertIn("music (extram_bss)", (FW / "extram.lf").read_text())


class Finger(unittest.TestCase):
    def test_no_swipe_up_to_home_on_music(self):
        # the other panels close with a swipe up from the bottom (notes_drag_cb); Music's
        # swipe up is the drawer, so it isn't one of them
        i = NAV.index("lv_obj_t *panels[] = {")
        self.assertNotIn("s_music", NAV[i:NAV.index("};", i)])

    def test_vertical_goes_to_the_sheets(self):
        d = body(MUSIC, "static void drag_tick(lv_timer_t *t)")
        self.assertIn("nav_music_sheet(0, dy, 0);", d)
        self.assertIn("nav_music_sheet(2, p.y - p0.y, ui_drag_velocity(&gy));", d)
        s = body(NAV, "void nav_music_sheet(int phase, int dy, float v)")
        self.assertIn("s_music_sheet = dy > 0 ? SHEET_CHAT : SHEET_TRAY;", s)   # down: chat, up: drawer
        self.assertIn("settle_v(s_music_sheet, open, toward);", s)
        self.assertIn("ui_drag_past_half(s_v[s_music_sheet] * SHEET_D, toward, SHEET_D)", s)

    def test_lists_scroll_before_the_sheets(self):
        d = body(MUSIC, "static void drag_tick(lv_timer_t *t)")
        self.assertIn("lv_obj_get_scroll_y(list) > 0", d)
        self.assertIn("lv_obj_get_scroll_bottom(list) > 0", d)

    def test_edge_swipes_reach_the_sheets_even_mid_list(self):
        # owner, 11 Dec 8:37: from the top edge down is always chat, from the bottom edge up
        # always the drawer, on Speakers and Recent too; elsewhere the list scrolls first
        d = body(MUSIC, "static void drag_tick(lv_timer_t *t)")
        self.assertIn("int edge = ui_drag_edge(p0.y, 466, UI_DRAG_EDGE_PX);", d)
        self.assertIn("bool from_edge = (edge < 0 && dy > 0) || (edge > 0 && dy < 0);", d)
        self.assertIn("if (list && !from_edge && ((dy > 0 && lv_obj_get_scroll_y(list) > 0)", d)
        i = d.index("int edge = ui_drag_edge(")
        self.assertLess(i, d.index("nav_music_sheet(0, dy, 0);"))
        self.assertLess(d.index("p0 = p;\n        off0 = s_off;"), i)   # p0 is where the finger went down

    def test_pages_follow_the_finger_and_spring(self):
        d = body(MUSIC, "static void drag_tick(lv_timer_t *t)")
        self.assertIn("strip_apply(NULL, (int32_t)x);", d)      # 1:1 with the finger
        self.assertIn("gp_rubber(", d)                          # past the ends
        self.assertIn("music_page_after(ui_drag_project(s_off, v), start_page)", d)   # the flick is projected
        self.assertIn("gp_spring(&s_off, strip_apply", MUSIC)

    def test_swipe_is_never_a_tap(self):
        for cb in ("static void play_cb", "static void rec_cb", "static void room_cb", "static void rep_cb"):
            self.assertIn("if (s_swiped) return;", body(MUSIC, cb), cb)

    def test_a_drag_on_a_slider_is_never_a_page(self):
        # owner, 11 Dec 8:07: drag the volume bars without dragging the screen itself
        d = body(MUSIC, "static void drag_tick(lv_timer_t *t)")
        start = d[d.index("if (pressed && mode == D_NONE)"):d.index("if (pressed) {")]
        self.assertIn("s_cur == PG_CTRL && hit(s_vrow, p, 0)", start)    # the Controls volume row
        self.assertIn("hit(s_sl[i].track, p, 22)", start)                # the Volume panel's sliders
        self.assertIn("mode = D_VOL;", start)
        self.assertIn("lv_indev_reset(in, NULL);", start)                # from the first touch
        vol = d[d.index("if (mode == D_VOL) {"):d.index("if (mode == D_WAIT) {")]
        self.assertNotIn("strip_apply", vol)
        self.assertNotIn("nav_music_sheet", vol)
        self.assertIn("return;", vol)

    def test_a_tap_on_the_volume_row_opens_the_panel(self):
        d = body(MUSIC, "static void drag_tick(lv_timer_t *t)")
        self.assertIn("if (!s_swiped && sl == -1) {\n            vp_show(true, 0);", d)

    def test_volume_panel_closes_with_a_swipe_right(self):
        d = body(MUSIC, "static void drag_tick(lv_timer_t *t)")
        self.assertIn("if (dx > 0 && LV_ABS(dx) > LV_ABS(dy)) {   // swipe right closes the Volume panel", d)
        self.assertIn("vp_show(!ui_drag_past_half(s_vp_x, v, PAGE_W), v);", d)


class Screens(unittest.TestCase):
    def test_opens_on_now_playing(self):
        self.assertIn("s_cur = PG_NOW;", body(MUSIC, "void music_shown(void)"))

    def test_one_minute_close_is_the_panels(self):
        # Music is a nav panel: screens_idle_tick's go(s_home) closes it like Settings
        self.assertIn("s_music = new_screen();", NAV)
        self.assertIn("go(s_music, LV_SCR_LOAD_ANIM_NONE);", NAV)
        self.assertIn("if (s_panel) go(s_home, LV_SCR_LOAD_ANIM_NONE);", body(NAV, "static void screens_idle_tick(void)"))

    def test_pictures_freed_when_closed(self):
        self.assertIn("if (s_music && a->var == s_music) music_hidden();", NAV)
        h = body(MUSIC, "void music_hidden(void)")
        self.assertIn("pic_free(&s_thumb[k].px", h)
        for buf in ("s_artpic", "s_bgpic"):   # off the screen; kept only while PSRAM has room (11 Dec 11:16)
            self.assertIn(f"pic_keep(&{buf}.px", h)

    def test_drawer_or_chat_take_over(self):
        t = body(NAV, "static void music_panel_tick(void)")
        self.assertIn("panel_close_now();", t)
        self.assertIn("panel_closed(&(lv_anim_t){ .var = s_music });", t)

    def test_wake_with_music_opens_it(self):
        self.assertIn("music_on_wake();", MAIN)
        w = body(MUSIC, "static void worker(void *arg)")
        self.assertIn("if (n > 0 && parse_summary(buf) && j.k == J_WAKE && s_d->any_playing)", w)
        t = body(MUSIC, "void music_tick(void)")
        self.assertIn("if (home && !talk_busy()) {", body(MUSIC, "void music_tick(void)"))

    def test_chat_card(self):
        self.assertIn("music_card_json(json) ? music_card_create(row, json) : weather_card_create(row, json)", NAV)
        self.assertIn("music_card_json(card) ? music_card_create(crow, card)", NAV)
        self.assertIn("static void card_cb(lv_event_t *e) { (void)e; nav_open_music(); }", MUSIC)

    def test_repeat_uses_the_shared_rule(self):
        self.assertIn("music_repeat_next(s_d->now.repeat)", body(MUSIC, "static void rep_cb(lv_event_t *e)"))

    def test_four_pages_in_order(self):
        self.assertIn("enum { PG_NOW = 0, PG_CTRL = 1, PG_SPEAKERS = 2, PG_RECENT = 3 };", MUSIC)
        self.assertIn("#define PAGES       4", MUSIC)
        b = body(MUSIC, "void music_build(lv_obj_t *panel)")
        self.assertIn("build_now(s_page[PG_NOW]);", b)
        self.assertIn("build_ctrl(s_page[PG_CTRL]);", b)
        self.assertIn('list_page(s_page[PG_SPEAKERS], "Speakers", "Tap to add or remove", NULL);', b)
        self.assertIn('list_page(s_page[PG_RECENT], "Recent", "", &s_rec_sub);', b)

    def test_now_playing_has_no_controls(self):
        n = body(MUSIC, "static void build_now(lv_obj_t *pg)")
        for c in ("play_cb", "next_cb", "shuf_cb", "rep_cb", "slider_make"):
            self.assertNotIn(c, n)

    def test_speakers_toggle_never_navigates(self):
        r = body(MUSIC, "static void room_cb(lv_event_t *e)")
        self.assertIn('post_job(J_ROOM, "toggle", s_d->rooms[i].name);', r)
        self.assertIn("music_untick_allowed(", r)
        self.assertNotIn("go_page", r)

    def test_recent_tap_slides_to_now_playing(self):
        self.assertIn("go_page(PG_NOW, 0);", body(MUSIC, "static void rec_cb(lv_event_t *e)"))


class Text(unittest.TestCase):
    """11 Dec 8:06: long titles wrapped onto three lines over the artist, and on Recent under
    the Apple Music tag. Every label in Music is one line that scrolls round, or fixed text."""
    def test_no_label_wraps(self):
        self.assertNotIn("LV_LABEL_LONG_WRAP", MUSIC)
        self.assertNotIn("LV_LABEL_LONG_DOT", MUSIC)   # DOT still wraps when the height is free

    def test_changing_text_is_one_line(self):
        # every label whose text comes from the bridge goes through one_line (or scrolls itself)
        self.assertIn("lv_obj_t *s = one_line(label(l, &inter_regular_17, COL_GREY, subtitle), 300);",
                      body(MUSIC, "static lv_obj_t *list_page("))   # "Plays in ..."
        for name in ("s_title", "s_sub", "s_note", "s_ctl_room"):
            m = re.search(rf"{name} = (one_line\()?", MUSIC)
            self.assertTrue(m and m.group(1), name)
        rec = body(MUSIC, "static void rec_fill(void)")
        self.assertIn("one_line(label(r, &inter_semibold_20, 0xFFFFFF, m->title), tw)", rec)
        self.assertIn("one_line(label(r, &inter_regular_15, COL_GREY, line), tw)", rec)
        spk = body(MUSIC, "static void spk_fill(void)")
        self.assertEqual(spk.count("one_line(label(row,"), 2)
        self.assertIn("LV_LABEL_LONG_SCROLL_CIRCULAR", body(MUSIC, "static void build_now(lv_obj_t *pg)"))   # the chip
        self.assertIn("LV_LABEL_LONG_SCROLL_CIRCULAR", body(MUSIC, "static lv_obj_t *one_line(lv_obj_t *l, int w)"))

    def test_service_tag_has_its_own_line(self):
        rec = body(MUSIC, "static void rec_fill(void)")
        self.assertIn("lv_obj_align(t, LV_ALIGN_TOP_LEFT, tx, 12);", rec)
        self.assertIn("lv_obj_align(s, LV_ALIGN_TOP_LEFT, tx, 41);", rec)
        self.assertIn("lv_obj_align(tag, LV_ALIGN_TOP_LEFT, tx, 66);", rec)   # under the grey line, not beside it


class Pictures(unittest.TestCase):
    def test_a_failed_picture_never_holds_up_the_others(self):
        # 11 Dec: the playing track's picture failed, was asked for every pass, and the
        # Recent pictures were never asked for
        w = body(MUSIC, "static void worker(void *arg)")
        self.assertIn('if (!fetch_pic(want, "220", ART_N, false)) { s_have_art[0] = 0; s_art_retry = t + PIC_RETRY_MS; }', w)
        self.assertIn("t >= s_art_retry", w)
        self.assertIn("if (have || t < s_thumb_retry[i]) continue;", w)

    def test_sizes_match_the_bridge(self):
        sonos = (ROOT / "companion/puffs_sonos.py").read_text()
        sizes = dict(re.findall(r'"(\w+)": \((\d+), \d+, [\d.]+\)', sonos))
        self.assertEqual(sizes["220"], "220")
        self.assertEqual(sizes["80"], "80")
        self.assertIn("#define ART_N   220", MUSIC)
        self.assertIn("#define THUMB_N 80", MUSIC)
        self.assertIn("#define CARD_N  64", MUSIC)


class Logic(unittest.TestCase):
    """music_logic.c, compiled here and called through ctypes."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "music_logic.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.music_page_after.argtypes = [ctypes.c_float, ctypes.c_int]
        cls.lib.music_repeat_next.restype = ctypes.c_char_p
        cls.lib.music_untick_allowed.restype = ctypes.c_bool
        cls.lib.music_untick_allowed.argtypes = [ctypes.c_bool, ctypes.c_int]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def page(self, off, v, start):
        return self.lib.music_page_after(off + v * 0.998 / (1 - 0.998), start)   # gp_project

    def test_page_choice(self):
        self.assertEqual(self.page(-466 - 100, 0, 1), 1)      # a short drag springs back
        self.assertEqual(self.page(-466 - 240, 0, 1), 2)      # past halfway: the next page
        self.assertEqual(self.page(-466 - 60, -1.2, 1), 2)    # a quick flick turns it too
        self.assertEqual(self.page(-466 + 60, 1.2, 1), 0)
        self.assertEqual(self.page(-3 * 466 - 300, -3.0, 3), 3)   # never past the last page (Recent)
        self.assertEqual(self.page(-300, -9.0, 0), 1)             # at most one page per swipe
        self.assertEqual(self.page(200, 3.0, 0), 0)               # never before Now playing

    def test_repeat_cycle(self):
        self.assertEqual([self.lib.music_repeat_next(r) for r in (b"off", b"all", b"one")], [b"all", b"one", b"off"])

    def test_slider_value(self):
        f = self.lib.music_slider_value
        self.assertEqual([f(-20, 200), f(0, 200), f(100, 200), f(200, 200), f(260, 200), f(5, 0)], [0, 0, 50, 100, 100, 0])

    def test_last_speaker_stays(self):
        f = self.lib.music_untick_allowed
        self.assertTrue(f(False, 1))     # adding is always fine
        self.assertTrue(f(True, 2))      # taking one of two out
        self.assertFalse(f(True, 1))     # the last one: it pauses instead

    def test_recent_grey_line(self):
        buf = ctypes.create_string_buffer(64)
        self.lib.music_rec_line(buf, 64, b"album", b"Bedroom", "2 h ago".encode())
        self.assertEqual(buf.value.decode(), "Album · Bedroom · 2 h ago")   # owner, 11 Dec 10:18
        self.lib.music_rec_line(buf, 64, b"album", b"", "3 min ago".encode())
        self.assertEqual(buf.value.decode(), "Album · 3 min ago")
        self.lib.music_rec_line(buf, 64, b"playlist", b"", b"")
        self.assertEqual(buf.value.decode(), "Playlist")

    def test_picture_cache_slots(self):
        # owner, 11 Dec 11:16: art kept, not fetched again; the last 3 of each kind, oldest out
        f = self.lib.music_pc_slot
        f.restype = ctypes.c_int
        K = ctypes.c_int * 6
        U = ctypes.c_int64 * 6
        self.assertEqual(f(K(0, 0, 0, 0, 0, 0), U(*[0] * 6), 6, 220, 3), 0)
        self.assertEqual(f(K(220, 156, 0, 0, 0, 0), U(5, 1, 0, 0, 0, 0), 6, 220, 3), 2)
        self.assertEqual(f(K(220, 220, 220, 156, 0, 0), U(9, 3, 7, 1, 0, 0), 6, 220, 3), 1)   # full: the oldest art
        self.assertEqual(f(K(220, 220, 220, 156, 0, 0), U(9, 3, 7, 1, 0, 0), 6, 156, 3), 4)   # backdrops have room
        k = self.lib.music_pic_key
        k.restype = ctypes.c_uint32
        self.assertEqual(k(b"http://a/b?x=1"), k(b"http://a/b?x=1"))
        self.assertNotEqual(k(b"http://a/b?x=1"), k(b"http://a/b?x=2"))
        self.assertNotEqual(k(b""), 0)

    def test_art_kept_when_music_closes_and_used_again(self):
        i = MUSIC.index("void music_hidden(void)")
        body = MUSIC[i:MUSIC.index("\n}\n", i)]
        self.assertIn("pic_keep(&s_artpic.px", body)
        self.assertIn("pic_keep(&s_bgpic.px", body)
        self.assertNotIn("pic_free(&s_artpic.px", body)
        self.assertIn("pc_only(", body)            # closed: only the playing track's stay
        self.assertIn("PSRAM free", body)          # logged before and after
        self.assertIn("pc_take(music_pic_key(want), ART_N)", MUSIC)   # asked for again: from the cache first
        self.assertIn("pc_take(music_pic_key(want), BG_N)", MUSIC)
        self.assertIn("heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < PC_FLOOR", MUSIC)

    def test_recent_card_names_every_room(self):
        self.assertIn('"rooms" : "room"', MUSIC)

    def test_home_is_now_playing_while_sonos_plays(self):
        # owner, 11 Dec 11:26 (mockup v5)
        f = self.lib.music_home_is_music
        f.restype = ctypes.c_bool
        f.argtypes = [ctypes.c_char_p, ctypes.c_int64]
        self.assertTrue(f(b"playing", -1))
        self.assertTrue(f(b"transitioning", -1))
        self.assertTrue(f(b"paused", 0))
        self.assertTrue(f(b"paused", 299_999))
        self.assertFalse(f(b"paused", 300_000))      # paused 5 min: the pal again
        self.assertFalse(f(b"stopped", -1))
        self.assertFalse(f(b"", -1))
        self.assertFalse(f(None, -1))
        t = body(MUSIC, "void music_tick(void)")
        self.assertIn("home && !talk_busy() && home_wanted()", t)            # wake, idle return, leaving an app
        self.assertIn("nav_home();", t)                                        # stopped: back to the pal
        self.assertIn("app_idle_ms() > 30000", t)                              # never while you're using it
        self.assertIn("(s_panel && !(s_panel == s_music && music_is_home()))", NAV)   # the idle return leaves it alone
        w = MUSIC[MUSIC.index("static int64_t next_home;"):]
        self.assertIn("next_home = now_ms() + 15000;", w[:400])                # on the pal: asked every 15 s

    def test_dozing_with_sonos_playing_shows_now_playing(self):
        # owner, 11 Dec 11:43: the sleeping pal showed while Sonos played
        self.assertIn("if (!music_doze() && !nav_chat_open()) nav_home();", MAIN)   # dozes on Now playing
        t = body(MUSIC, "void music_tick(void)")
        self.assertNotIn("awake", t)                       # opens while dozing too
        self.assertIn("s_home_idle = home && !s_open;", t) # the 15 s check runs while dozing

    def test_backdrop_made_screen_sized_smoothly(self):
        # owner, 11 Dec 12:33: blocky at 3x, and it vanished on every swipe
        f = self.lib.music_upscale_backdrop
        sn, dn = 156, 466
        src = (ctypes.c_uint16 * (sn * sn))()
        for y in range(sn):
            for x in range(sn):
                src[y * sn + x] = ((x * 31 // (sn - 1)) << 11) | ((y * 63 // (sn - 1)) << 5) | 8
        dst = (ctypes.c_uint16 * (dn * dn))()
        f(src, sn, dst, dn)
        red = [dst[200 * dn + x] >> 11 for x in range(dn)]
        self.assertLessEqual(red[0], 1)
        self.assertGreaterEqual(red[-1], 30)
        self.assertTrue(all(abs(red[i + 1] - red[i]) <= 2 for i in range(dn - 1)))   # no 3 px blocks: smooth steps
        runs, run = [], 1
        for i in range(1, dn):
            if red[i] == red[i - 1]: run += 1
            else: runs.append(run); run = 1
        self.assertLess(max(runs), 30)                       # the dither breaks up flat bands
        src2 = (ctypes.c_uint16 * (sn * sn))(*([0x4208] * (sn * sn)))   # a flat grey stays that grey (+- dither)
        f(src2, sn, dst, dn)
        self.assertTrue(all(abs((dst[i] >> 11) - 8) <= 1 for i in range(0, dn * dn, 997)))

    def test_speakers_selected_first(self):
        f = self.lib.music_order_selected
        B, I = ctypes.c_bool * 5, ctypes.c_int * 5
        o = I()
        f(B(False, True, False, True, True), 5, o)
        self.assertEqual(list(o), [1, 3, 4, 0, 2])
        g = self.lib.music_playing_index
        self.assertEqual(g(B(False, False, True, False, False), 5), 2)
        self.assertEqual(g(B(False, False, False, False, False), 5), -1)

    def test_backdrop_strips(self):
        # owner's keychain, 11 Dec 12:51: largest PSRAM piece 376 KB, free 718 KB: the 424 KB one never fit
        f = self.lib.music_backdrop_strips
        f.argtypes = [ctypes.c_size_t, ctypes.c_size_t, ctypes.c_int, ctypes.c_int, ctypes.c_size_t]
        KB = 1024
        n = f(718 * KB, 376 * KB, 466, 8, 200 * KB)
        self.assertEqual(n, 3)                                   # 156 rows, 142 KB each <= half of 376
        self.assertLessEqual(-(-466 // n) * 466 * 2, 376 * KB // 2)
        self.assertEqual(f(718 * KB, 150 * KB, 466, 8, 200 * KB), 6)   # small pieces: more strips
        self.assertEqual(f(600 * KB, 376 * KB, 466, 8, 200 * KB), 0)   # not 200 KB left over: the 3x one
        self.assertEqual(f(2000 * KB, 40 * KB, 466, 8, 200 * KB), 0)   # pieces too small even for 8
        # strips made apart meet with no seam: the same pixels as made whole
        g, rows = self.lib.music_upscale_backdrop_rows, self.lib.music_upscale_backdrop
        sn, dn = 156, 466
        src = (ctypes.c_uint16 * (sn * sn))(*[(i * 2654435761) & 0xFFFF for i in range(sn * sn)])
        whole = (ctypes.c_uint16 * (dn * dn))()
        rows(src, sn, whole, dn)
        part = (ctypes.c_uint16 * (dn * dn))()
        for y0 in range(0, dn, 117):
            y1 = min(dn, y0 + 117)
            g(src, sn, ctypes.byref(part, y0 * dn * 2), dn, y0, y1)
        self.assertEqual(list(part), list(whole))

    def test_sonos_playing_anywhere_counts(self):
        f = self.lib.music_pick_playing
        f.restype = ctypes.c_int
        B = ctypes.c_bool * 4
        # chosen: Bedroom (idle); Office leads a playing group, Move plays with it
        self.assertEqual(f(B(False, True, True, False), B(True, True, False, True), B(True, False, False, False), 4), 1)
        self.assertEqual(f(B(True, True, False, False), B(True, True, True, True), B(True, False, False, False), 4), -1)  # chosen plays
        self.assertEqual(f(B(False, False, False, False), B(True, True, True, True), B(True, False, False, False), 4), -1)
        self.assertIn("|| s_d->any_playing", body(MUSIC, "static bool home_wanted(void)   //"))
        fp = body(MUSIC, "static void follow_playing(void)")
        self.assertIn("app_idle_ms() < 30000", fp)          # not while you're using it
        self.assertIn('post_job(J_ROOM, "select"', fp)
        self.assertIn('!strcmp(j.a, "select") && sd_ready() && sd_select(j.v)', MUSIC)

    def test_backdrop_behind_every_page(self):
        b = MUSIC[MUSIC.index("s_panel = panel;"):]
        b = b[:b.index("build_vp(panel);")]
        self.assertIn("s_bg = lv_image_create(panel);", b)        # the panel's, behind the strip
        self.assertLess(b.index("s_bg = lv_image_create(panel);"), b.index("s_strip = lv_obj_create(panel);"))
        self.assertIn("s_vp_bg = lv_image_create(s_vp);", MUSIC)   # and the Volume panel's own
        self.assertNotIn("s_bg = lv_image_create(pg);", MUSIC)
        t = body(MUSIC, "void music_tick(void)")
        self.assertIn("lv_obj_is_scrolling(s_rec_list)", t)        # hidden while a list scrolls (fps)

    def test_kept_art_freed_when_another_app_opens(self):
        # 11 Dec 11:24 run: kept art left Pals 136 KB in one piece
        self.assertIn("if (target != s_music) music_drop_pictures();", NAV)
        self.assertIn("void music_drop_pictures(void) { if (!s_open) pc_only(0); }", MUSIC)
        f = self.lib.music_keep_on_close
        f.restype = ctypes.c_bool
        f.argtypes = [ctypes.c_size_t, ctypes.c_size_t]
        pair = (220 * 220 + 156 * 156) * 2
        self.assertFalse(f(576 * 1024, pair))        # home's usual largest block: freed
        self.assertFalse(f(900 * 1024, pair))
        self.assertTrue(f(1200 * 1024, pair))
        self.assertIn("music_keep_on_close(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)", body(MUSIC, "void music_hidden(void)"))

    def test_speaker_card_tap_anywhere(self):
        # owner, 11 Dec 10:52: a tap on the card (not just the tick) picks the speaker. The card is
        # the button; what's on it takes no touches; and a refresh no longer deletes the card under
        # the finger (that's what lost the taps).
        i = MUSIC.index("static void spk_fill(void)")
        body = MUSIC[i:MUSIC.index("\n}\n", i)]
        self.assertIn("list_row(s_spk_list, REC_H, room_cb", body)   # as tall as Recent (12:37)
        fast = body[:body.index("if (s_finger_down || (!same && scrolled)) return;")]
        self.assertIn("spk_same_rooms()", fast)
        self.assertNotIn("lv_obj_delete", fast)          # same rooms: updated in place
        self.assertIn("if (s_finger_down || (!same && scrolled)) return;", body)   # new rooms: never under a finger
        for helper in ("static lv_obj_t *label(", "static lv_obj_t *box("):
            j = MUSIC.index(helper)
            self.assertIn("LV_OBJ_FLAG_CLICKABLE", MUSIC[j:MUSIC.index("\n}\n", j)])   # removed: taps go to the card
        j = MUSIC.index("static void pressable(")
        self.assertIn("lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE)", MUSIC[j:j + 200])
        self.assertIn("ui_press_add(o)", MUSIC[j:j + 200])

    def test_no_plays_in_line_on_recent(self):
        self.assertNotIn('"Plays in %s"', MUSIC)
        self.assertIn("hide(s_rec_sub, true);", MUSIC)

    def test_inter_everywhere_but_symbols(self):
        fonts = set(re.findall(r"&(\w+_\d+)", MUSIC))
        self.assertTrue(all(f.startswith(("inter_", "lv_font_montserrat_")) for f in fonts), fonts)
        for m in re.finditer(r"label\([^,]+, &lv_font_montserrat_\d+, [^,]+, ([^)]+)\)", MUSIC):
            self.assertTrue(m.group(1).startswith("LV_SYMBOL_"), m.group(0))   # Montserrat only for glyphs


if __name__ == "__main__":
    unittest.main()


class BackdropOffWhileMoving(unittest.TestCase):
    """11 Dec 9:45 (frame meter): the 3x backdrop is scaled in software every frame it moves, so
    Controls swipes ran 12-21 fps. It's hidden while pages, the Volume panel or a sheet move, with
    the picture's average colour behind it, and shown again when they settle."""
    SRC = (FW / "music.c").read_text()

    def body(self, sig):
        i = self.SRC.index(sig)
        return self.SRC[i:self.SRC.index("\n}\n", i)]

    def test_hidden_when_anything_moves(self):
        dt = self.body("static void drag_tick(")
        for start in ("mode = D_PAGE;", "mode = D_VPCLOSE;", "mode = D_SHEET;"):
            i = dt.index(start)
            self.assertIn("backdrops_moving(true)", dt[i:i + 200], start)
        self.assertIn("backdrops_moving(true)", self.body("static void go_page("))
        self.assertIn("backdrops_moving(true)", self.body("static void vp_show("))

    def test_back_when_settled(self):
        self.assertIn("backdrops_moving(false)", self.SRC[self.SRC.index("static void strip_done("):][:200])
        self.assertIn("backdrops_moving(false)", self.SRC[self.SRC.index("static void vp_done("):][:200])
        tick = self.body("void music_tick(")
        self.assertIn("!s_finger_down && !gp_spring_running(&s_off) && !gp_spring_running(&s_vp_x)", tick)

    def test_new_picture_never_shown(self):
        v = self.SRC[self.SRC.index("static void backdrop_vis(void)"):][:400]
        self.assertIn("hide(s_bg, true);", v)

    def test_tint_behind_it(self):
        self.assertIn("backdrop_tint(s_bgpic.px, BG_N);", self.SRC)
        self.assertIn("backdrop_tint(NULL, 0);", self.SRC)


class PlayingScreenWhite(unittest.TestCase):
    """Owner, 11 Dec 10:58: shuffle and repeat icons white; "Office +4" white, about chat size."""
    src = (Path(__file__).resolve().parents[2] / "firmware/main/music.c").read_text()

    def test_shuffle_repeat_always_white(self):
        # 12:29: drawn as previous and next are (66 px buttons, Montserrat 36, white)
        self.assertIn("66, 0, LV_SYMBOL_SHUFFLE, &lv_font_montserrat_36, 0xFFFFFF, shuf_cb", self.src)
        self.assertIn("66, 0, LV_SYMBOL_LOOP, &lv_font_montserrat_36, 0xFFFFFF, rep_cb", self.src)
        self.assertIn("66, 0, LV_SYMBOL_PREV, &lv_font_montserrat_36, 0xFFFFFF, prev_cb", self.src)
        self.assertNotIn("n->shuffle ? 0xFFFFFF : COL_GREY", self.src)
        self.assertNotIn("rep ? 0xFFFFFF : COL_GREY", self.src)


    def test_now_playing_text_larger_lighter_soft_shadow(self):
        # owner, 11 Dec 12:28 / 12:29 ("too heavy, less intense"): no band, a faint 1 px shadow copy
        self.assertIn('s_sub = one_line(label(pg, &inter_regular_22, COL_SUBTEXT', self.src)
        self.assertIn("#define COL_SUBTEXT 0xECECEC", self.src)
        self.assertIn("lv_obj_set_style_text_opa(s_title_sh, SHADOW_OPA, 0);", self.src)
        self.assertIn("#define SHADOW_OPA  90", self.src)
        f = self.src[self.src.index("static void now_fill(void)"):]
        f = f[:f.index("\n}\n")]
        self.assertLess(f.index("set_text(s_title_sh, title);"), f.index("set_text(s_title, title);"))   # same tick: marquees in step
        self.assertIn("set_text(s_sub_sh, sub);", f)
        self.assertIn("hide(s_title_sh, none);", f)

    def test_volume_track_lighter(self):
        self.assertIn("lv_obj_set_style_bg_opa(*track, TRACK_OPA, 0);", self.src)
        self.assertIn("label(s_vrow, &lv_font_montserrat_22, 0xFFFFFF, LV_SYMBOL_VOLUME_MAX)", self.src)

    def test_room_label_white_26(self):
        self.assertIn("s_ctl_room = one_line(label(pg, &inter_regular_26, 0xFFFFFF", self.src)   # the chat's size


class Dec11Afternoon(unittest.TestCase):
    """owner, 11 Dec 12:37-12:38: the Speakers page, Recent's order, dimming back to Now playing"""
    SRC = (FW / "music.c").read_text()
    PRESS = (FW / "ui_press.c").read_text()
    NAV = (FW / "nav.c").read_text()

    def body(self, head):
        b = self.SRC[self.SRC.index(head):]
        return b[:b.index("\n}\n")]

    def test_reset_unsquishes_the_card(self):
        # LVGL 9's lv_indev_reset sends no PRESS_LOST: a card stayed at 86% (the inset Theater card)
        self.assertIn("void ui_press_cancel(void)", self.PRESS)
        self.assertIn("LV_EVENT_DELETE", self.PRESS)
        for src in (self.SRC, (FW / "watch.c").read_text()):
            i = 0
            while True:
                i = src.find("lv_indev_reset(in, NULL);", i + 1)
                if i < 0: break
                self.assertIn("ui_press_cancel();", src[i - 120:i])

    def test_speaker_cards_as_tall_as_recent(self):
        self.assertIn("list_row(s_spk_list, REC_H, room_cb", self.SRC)

    def test_speakers_sorted_safely(self):
        f = self.body("static void spk_fill(void)")
        self.assertIn("music_order_selected(sel, s_d->nr, ord);", f)
        self.assertIn("!s_finger_down && now_ms() - s_toggled_at > 2000", f)   # never under a finger
        self.assertIn("set_text(s_spk_line[r], spk_line(m));", f)            # in place otherwise
        self.assertIn("int i = room_index(s_room_names[row]);", self.body("static void room_cb("))

    def test_group_named_one_way(self):
        f = self.body("static const char *spk_line(const mroom_t *m)")
        self.assertIn("m->selected && m->playing && *m->with", f)

    def test_recent_playing_first(self):
        self.assertIn("int k = music_playing_index(pl, s_d->nrec);", self.SRC)
        self.assertIn("memmove(&s_d->rec[1], &s_d->rec[0], sizeof(mrec_t) * k);", self.SRC)

    def test_dims_back_to_now_playing(self):
        f = self.body("bool music_doze(void)")
        self.assertIn("!home_wanted()", f)
        self.assertIn("nav_close_sheets();", f)                       # the drawer, an idle chat
        self.assertIn("if (vp_open()) vp_show(false, 0);", f)         # the Volume panel
        self.assertIn("if (s_cur != PG_NOW) go_page(PG_NOW, 0);", f)  # Controls, Speakers, Recent
        self.assertIn("nav_open_music();", f)                         # another app, or home
        self.assertIn("talk_busy()", f)                               # not mid-conversation
        self.assertIn("void nav_close_sheets(void)", self.NAV)
        self.assertIn("s_cur = PG_NOW;   // it always opens on Now playing", self.SRC)   # waking lands there


class GradientBackdrop(unittest.TestCase):
    """Owner, 11 Dec 12:59: "the cheaper gradient": three glows of the cover's colours on a dark
    base instead of the 424 KB screen-sized picture (it never fit: "drawn 3x")."""
    src = (Path(__file__).resolve().parents[2] / "firmware/main/music.c").read_text()

    def body(self, sig):
        b = self.src[self.src.index(sig):]
        return b[:b.index("\n}\n")]

    def test_no_big_picture(self):
        self.assertNotIn("bg_big_make", self.src)
        self.assertNotIn("lv_image_set_scale(bgs[b], 256 * 3)", self.src)
        t = self.body("static void backdrop_tint(")
        self.assertNotIn("malloc", t)
        self.assertNotIn("lv_obj_create", t)   # objects made once (glow_init), only colours change

    def test_three_glows_darkened(self):
        t = self.body("static void backdrop_tint(")
        for r in ("region_avg(px, n, 0, n / 2, 0, n / 2)", "region_avg(px, n, n / 2, n, 0, n / 2)",
                  "region_avg(px, n, 0, n, n / 2, n)"):
            self.assertIn(r, t)
        self.assertIn("LV_GRAD_DIR_HOR", t)
        self.assertIn("* 65 / 100", self.body("static lv_color_t region_avg("))
        self.assertIn("LV_GRAD_DIR_VER", self.body("static void glow_init("))

    def test_once_per_track(self):
        self.assertEqual(self.src.count("backdrop_tint(s_bgpic.px, BG_N);"), 1)
        self.assertEqual(self.src.count("glow_init("), 3)   # definition + pages + Volume panel

    def test_two_stops_only(self):   # CONFIG_LV_GRADIENT_MAX_STOPS=2
        self.assertNotIn("lv_grad_init_stops", self.src)

    def test_cache_keeps_one(self):
        self.assertIn("#define PC_KEEP  1 ", self.src)
