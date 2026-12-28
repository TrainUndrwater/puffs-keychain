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
    def test_icon_ends_the_first_row(self):
        # Sonos ends the first row, Cameras starts the second (Haptics left the drawer, 21 Dec 12:53 PM)
        self.assertLess(NAV.index('&icon_music, "Sonos")'), NAV.index('&icon_cameras, "Cameras")'))
        self.assertIn("icon_tile(TILE_MUSIC, APPS_COL(2), APPS_ROW(0)", NAV)
        self.assertIn('"icons_z.c"', (FW / "CMakeLists.txt").read_text())   # its icon deflated there (27 Dec)
        self.assertIn("IZ_MUSIC", (FW / "icons_z.h").read_text())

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
        self.assertIn("if (phase == 0 && dy > 0) s_music_sheet = MUSIC_PULL_HOME;", s)   # down: home (20 Dec), up: drawer
        self.assertIn("settle_v(s_music_sheet, open, toward);", s)
        self.assertIn("ui_drag_settle_open(0, s_v[s_music_sheet] * SHEET_D, toward, SHEET_D)", s)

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
        self.assertIn("strip_apply(NULL, (int32_t)ui_carousel_follow(off0 + dx, PAGES, PAGE_W));", d)   # 1:1, past the ends
        self.assertIn("ui_carousel_target(s_off, v, start_page, PAGES, PAGE_W)", d)   # the flick is projected (the shared carousel)
        self.assertIn("ui_carousel_settle(&s_off, strip_apply", MUSIC)

    def test_swipe_is_never_a_tap(self):
        for cb in ("static void play_cb", "static void rec_cb", "static void room_cb", "static void rep_cb"):
            self.assertIn("if (s_swiped) return;", body(MUSIC, cb), cb)

    def test_a_drag_on_a_slider_is_never_a_page(self):
        # owner, 11 Dec 8:07 / 1:07: a sideways drag on a slider's row is that slider, never the page;
        # what it is gets decided once the finger has moved (music_vol_gesture)
        d = body(MUSIC, "static void drag_tick(lv_timer_t *t)")
        start = d[d.index("if (pressed && mode == D_NONE)"):d.index("if (pressed) {")]
        self.assertNotIn("hit(s_vsl.pill", start)                                     # Controls has no volume row: the ring
        self.assertIn("hit(s_sl[i].pill, p, 0)", start)                                 # a Volume panel slider
        self.assertNotIn("mode = D_VOL;", start)                                       # not from the first touch
        self.assertIn("int g = music_vol_gesture(dx, dy, vp_open(), sl >= -1, p0.x);", d)
        vol = d[d.index("if (mode == D_VOL) {"):d.index("if (mode == D_WAIT) {")]
        self.assertNotIn("strip_apply", vol)
        self.assertNotIn("nav_music_sheet", vol)
        self.assertIn("music_vol_drag(v_start, dx, lv_obj_get_width(s->pill))", vol)  # from where it was
        self.assertIn("v_now = pill_now(s);", d)                                       # from where it was, on the curve
        self.assertIn("v_start = music_vol_to_pos_cap(v_now, slider_cap(s));", d)

    def test_a_tap_on_the_ring_opens_the_panel(self):
        d = body(MUSIC, "static void drag_tick(lv_timer_t *t)")
        rel = d[d.index("    // released"):]
        self.assertIn("if (rg && s_d->now.nmem > 1) vp_show(true, 0);", rel)   # a tap on the ring (no volume row now)
        self.assertIn("vp_open() && hit(s_vp_title, p, 12)) vp_show(false, 0);", rel)   # a tap on "Volume" closes
        tap = rel[rel.index("if (mode == D_WAIT) {"):rel.index("} else if (mode == D_VOL) {")]
        self.assertNotIn("send_volume", tap)                                          # a tap: never a volume

    def test_volume_panel_closes_with_a_swipe_right(self):
        d = body(MUSIC, "static void drag_tick(lv_timer_t *t)")
        self.assertIn("if (g == MG_CLOSE) {", d)
        self.assertIn("vp_show(!ui_drag_past_half(s_vp_x, v, PAGE_W), v);", d)
        self.assertIn("#define VP_COL_W 280", MUSIC)   # a narrow column: wide gutters to swipe on (owner, 1:08; 13 Dec)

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
        # 27 Dec 16:56: the playing cover goes into its boot block and its own copy is freed
        self.assertIn("memcpy(s_cfix, s_artpic.px, ART_N * ART_N * 2); s_cfix_key = s_artpic.key;", h)
        self.assertIn("pic_free(&s_artpic.px, &s_artpic.dsc);", h)

    def test_drawer_or_chat_take_over(self):
        t = body(NAV, "static void music_panel_tick(void)")
        self.assertIn("panel_close_now();", t)
        self.assertIn("panel_closed(&(lv_anim_t){ .var = s_music });", t)

    def test_wake_with_music_opens_it(self):
        self.assertIn("music_on_wake();", MAIN)
        w = body(MUSIC, "static void worker(void *arg)")
        self.assertIn("if (n > 0 && parse_summary(buf) && j.k == J_WAKE && s_d->any_playing)", w)
        t = body(MUSIC, "void music_tick(void)")
        self.assertIn("if (home && !talk_busy() && (!asked || home_open_wanted())) {", body(MUSIC, "void music_tick(void)"))

    def test_chat_card(self):
        f = body(NAV, "static lv_obj_t *chat_card_create(lv_obj_t *row, const char *json)")   # one maker for both kinds
        self.assertIn("if (music_card_json(json)) return music_card_create(row, json);", f)
        self.assertIn("lv_obj_t *card = weather_card_create(row, json, s_bubble_r);", f)
        self.assertIn("if (!chat_card_create(crow, e->card))", NAV)   # restored from the history
        self.assertIn("lv_obj_t *card = chat_card_create(row, json);", NAV)
        self.assertIn("nav_open_music();", body(MUSIC, "static void card_cb(lv_event_t *e)"))

    def test_repeat_uses_the_shared_rule(self):
        self.assertIn("music_repeat_next(s_d->now.repeat)", body(MUSIC, "static void rep_cb(lv_event_t *e)"))

    def test_three_pages_in_order(self):   # 27 Dec: Speakers is the room chip's sheet, not a page
        self.assertIn("enum { PG_NOW = 0, PG_CTRL = 1, PG_RECENT = 2 };", MUSIC)
        self.assertIn("#define PAGES       3", MUSIC)
        self.assertNotIn("PG_SPEAKERS", MUSIC)
        b = body(MUSIC, "void music_build(lv_obj_t *panel)")
        self.assertIn("build_now(s_page[PG_NOW]);", b)
        self.assertIn("build_ctrl(s_page[PG_CTRL]);", b)
        self.assertNotIn('"Speakers"', b)
        self.assertIn('list_page(s_page[PG_RECENT], "Recent", "", &s_rec_sub);', b)
        self.assertIn('s_spk_list = list_page(s_pick, "Speakers", "Tap a name to control it", NULL);', MUSIC)

    def test_now_playing_has_the_transport_only(self):
        # proposed-17 (owner, 12 Dec 10:12 PM): previous / play / next under the title, nothing else
        n = body(MUSIC, "static void build_now(lv_obj_t *pg)")
        for c in ("play_cb", "next_cb", "prev_cb"):
            self.assertIn(c, n)
        for c in ("shuf_cb", "rep_cb", "pill_make"):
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
        # DOT wraps when the height is free: only the room chip has it, held to one line
        self.assertEqual(MUSIC.count("LV_LABEL_LONG_DOT"), 1)
        self.assertIn("lv_obj_set_height(s_chip_l, lv_font_get_line_height(&inter_semibold_17));", MUSIC)

    def test_changing_text_is_one_line(self):
        # every label whose text comes from the bridge goes through one_line (or scrolls itself)
        self.assertIn("lv_obj_t *s = glow_line(glow_label(l, &inter_semibold_17, 0xFFFFFF, subtitle), 300, LV_TEXT_ALIGN_CENTER);",
                      body(MUSIC, "static lv_obj_t *list_page("))   # "Plays in ..."
        for name in ("s_title", "s_sub", "s_note", "s_ctl_room"):
            m = re.search(rf"{name} = (one_line\(|glow_line\()?", MUSIC)
            self.assertTrue(m and m.group(1), name)
        rec = body(MUSIC, "static void rec_fill(void)")   # the card library's lines are one line each (dots)
        self.assertIn("ui_card_set_main(c, m->title);", rec)
        self.assertIn("ui_card_set_sub(c, line);", rec)
        spk = body(MUSIC, "static lv_obj_t *sheet_row(int r, const mroom_t *m)")
        self.assertIn("ui_card_set_main(c, m->name);", spk)
        self.assertIn("LV_LABEL_LONG_DOT", body(MUSIC, "static void build_now(lv_obj_t *pg)"))   # the chip: cut, "+ N" whole
        self.assertIn("LV_LABEL_LONG_SCROLL_CIRCULAR", body(MUSIC, "static lv_obj_t *one_line(lv_obj_t *l, int w)"))

    def test_recent_on_the_card_library(self):
        # owner approved the card library, 13 Dec: cover in the lead slot, title, grey line; the
        # playing one says "Playing \u00b7 <room>", has the equalizer and the only marquee
        rec = body(MUSIC, "static void rec_fill(void)")
        self.assertIn("list_card(s_rec_list, m->playing, rec_cb", rec)
        self.assertIn("box(lead, THUMB_N, THUMB_N, THUMB_R, 0x3A3A3C)", rec)
        self.assertIn("lv_image_create(lead)", rec)
        self.assertIn('"Playing \\xc2\\xb7 %s"', rec)
        self.assertIn("if (m->playing) equalizer(c);", rec)
        self.assertEqual(rec.count("LV_LABEL_LONG_SCROLL_CIRCULAR"), 1)
        self.assertIn("lv_label_set_long_mode(ui_card_main_label(c), LV_LABEL_LONG_SCROLL_CIRCULAR);", rec)
        self.assertIn("if (trail) ui_card_set_trail(c, CARD_TRAIL);", body(MUSIC, "static lv_obj_t *list_card("))
        self.assertNotIn("lv_obj_get_child(c, 1)", MUSIC)   # no reaching into the card's insides
        self.assertNotIn("COL_APPLE", rec)          # the service pill is gone with the old card
        lc = body(MUSIC, "static lv_obj_t *list_card(")
        self.assertIn("ui_card_create(list, LIST_CARD_W)", lc)
        self.assertIn("pressable(c, cb, ud);", lc)   # ui_press: the shared squish, no scaled layer
        self.assertNotIn("transform_scale", lc)
        self.assertNotIn("list_row(", MUSIC)
        self.assertIn("lv_obj_set_style_pad_row(l, UI_CARD_GAP, 0);", body(MUSIC, "static lv_obj_t *list_page("))


class Pictures(unittest.TestCase):
    def test_a_failed_picture_never_holds_up_the_others(self):
        # 11 Dec: the playing track's picture failed, was asked for every pass, and the
        # Recent pictures were never asked for
        w = body(MUSIC, "static void worker(void *arg)")
        self.assertIn('if (!fetch_pic(want, "140", ART_N, false)) {', w)
        self.assertIn("t >= s_art_retry", w)
        self.assertIn("if (!*want || have || t < s_thumb_retry[i]) continue;", w)

    def test_sizes_match_the_bridge(self):
        sonos = (ROOT / "companion/puffs_sonos.py").read_text()
        sizes = dict(re.findall(r'"(\w+)": \((\d+), \d+, [\d.]+\)', sonos))
        self.assertEqual(sizes["140"], "140")   # Now playing, under the volume ring
        self.assertEqual(sizes["92"], "92")
        self.assertIn("#define ART_N   140", MUSIC)
        self.assertIn("#define THUMB_N 92", MUSIC)
        self.assertIn('fetch_pic(want, "92", THUMB_N, false)', MUSIC)
        self.assertIn("#define CARD_N  92", MUSIC)   # the chat card's cover (16 Dec)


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
        self.assertEqual(self.page(-2 * 466 - 300, -3.0, 2), 2)   # never past the last page (Recent)
        self.assertEqual(self.page(-300, -9.0, 0), 1)             # at most one page per swipe
        self.assertEqual(self.page(200, 3.0, 0), 0)               # never before Now playing (20 Dec: no Home page)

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
        self.assertNotIn("pic_keep(&s_artpic.px", body)   # 27 Dec: the cover's own copy goes, the boot block keeps it
        self.assertIn("pc_only(0);", body)          # closed: every other picture goes
        self.assertIn("jpg_drop();", body)
        self.assertIn("PSRAM free", body)          # logged before and after
        self.assertIn("pc_take(music_pic_key(want), ART_N)", MUSIC)   # asked for again: from the cache first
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
        self.assertIn("home && !talk_busy() && home_open_wanted()", t)       # wake, idle return, leaving an app: only for music playing now
        self.assertIn("nav_home();", t)                                        # stopped: back to the pal
        self.assertIn("app_idle_ms() > 30000", t)                              # never while you're using it
        self.assertIn("(s_panel && !(music_up_home() && !music_off_now()))", NAV)   # the idle return leaves it alone
        w = MUSIC[MUSIC.index("static int64_t next_home;"):]
        self.assertIn("next_home = now_ms() + 15000;", w[:400])                # on the pal: asked every 15 s

    def test_dozing_with_sonos_playing_shows_now_playing(self):
        # owner, 11 Dec 11:43: the sleeping pal showed while Sonos played
        self.assertIn("if (!music_doze() && !nav_chat_open()) nav_home();", MAIN)   # dozes on Now playing
        t = body(MUSIC, "void music_tick(void)")
        self.assertNotIn("awake", t)                       # opens while dozing too
        self.assertIn("s_home_idle = home && !s_open;", t) # the 15 s check runs while dozing

    def test_speakers_selected_first(self):
        f = self.lib.music_order_selected
        B, I = ctypes.c_bool * 5, ctypes.c_int * 5
        o = I()
        f(B(False, True, False, True, True), 5, o)
        self.assertEqual(list(o), [1, 3, 4, 0, 2])
        g = self.lib.music_playing_index
        self.assertEqual(g(B(False, False, True, False, False), 5), 2)
        self.assertEqual(g(B(False, False, False, False, False), 5), -1)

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
        self.assertIn("glow_init(panel, 0);", b)        # the panel's, behind the strip
        self.assertLess(b.index("glow_init(panel, 0);"), b.index("s_strip = lv_obj_create(panel);"))
        self.assertIn("glow_init(s_vp, 1);", MUSIC)      # and the Volume panel's own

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
        self.assertNotIn("music_keep_on_close(", body(MUSIC, "void music_hidden(void)"))   # 27 Dec: all go at close

    def test_speaker_card_tap_anywhere(self):
        # owner, 11 Dec 10:52: a tap on the card (not just the tick) picks the speaker. The card is
        # the button; what's on it takes no touches; and a refresh no longer deletes the card under
        # the finger (that's what lost the taps).
        i = MUSIC.index("static void spk_fill(void)")
        body = MUSIC[i:MUSIC.index("\n}\n", i)]
        self.assertIn("s_spk_card[r] = sheet_row(r, m);", body)   # the card library's card, the circle its own target
        row = MUSIC[MUSIC.index("static lv_obj_t *sheet_row("):]
        row = row[:row.index("\n}\n")]
        self.assertIn("pressable(c, room_pick_cb, (void *)(intptr_t)r);", row)   # the name: control it
        self.assertIn("pressable(hit, room_cb, (void *)(intptr_t)r);", row)      # the circle: in or out
        fast = body[:body.index("if (s_spk_n >= 0 && (s_finger_down || (!same && scrolled))) return;")]
        self.assertIn("spk_same_rooms()", fast)
        self.assertNotIn("lv_obj_delete", fast)          # same rooms: updated in place
        self.assertIn("if (s_spk_n >= 0 && (s_finger_down || (!same && scrolled))) return;", body)   # new rooms: never under a finger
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
        # (montserrat_<px>_cut: Montserrat 48/36 cut to the glyphs used, lean program 27 Dec)
        self.assertTrue(all(f.startswith(("inter_", "lv_font_montserrat_", "montserrat_")) for f in fonts), fonts)
        for m in re.finditer(r"label\([^,]+, &(?:lv_font_montserrat_\d+|montserrat_\d+_cut), [^,]+, ([^)]+)\)", MUSIC):
            self.assertTrue(m.group(1).startswith("LV_SYMBOL_"), m.group(0))   # Montserrat only for glyphs


if __name__ == "__main__":
    unittest.main()


class PlayingScreenWhite(unittest.TestCase):
    """Owner, 11 Dec 10:58: shuffle and repeat icons white; "Office +4" white, about chat size."""
    src = (Path(__file__).resolve().parents[2] / "firmware/main/music.c").read_text()

    def test_shuffle_repeat_always_white(self):
        # 12:29: drawn as previous and next are (66 px buttons, Montserrat 36, white)
        # proposed-20 (13 Dec): 60 px round buttons, white when on, translucent when off, no dot
        self.assertIn("CT_SR_D, 0xFFFFFF, LV_SYMBOL_SHUFFLE, &lv_font_montserrat_28, 0x000000, shuf_cb", self.src)
        self.assertIn("CT_SR_D, 0xFFFFFF, LV_SYMBOL_LOOP, &lv_font_montserrat_28, 0x000000, rep_cb", self.src)
        self.assertIn("#define CT_SR_D        60", (Path(__file__).resolve().parents[2] / "firmware/main/music_logic.h").read_text())
        self.assertIn("lv_obj_set_style_bg_opa(b, on ? LV_OPA_COVER : MAT_OPA, 0);", self.src)
        self.assertNotIn("s_shuf_dot", self.src)
        self.assertNotIn("n->shuffle ? 0xFFFFFF : COL_GREY", self.src)
        self.assertNotIn("rep ? 0xFFFFFF : COL_GREY", self.src)


    def test_now_playing_text_larger_lighter_soft_shadow(self):
        # owner, 11 Dec 12:28 / 12:29 ("too heavy, less intense"): no band, a faint 1 px shadow copy
        self.assertIn('s_sub = one_line(label(pg, &inter_regular_22, 0xFFFFFF, ""), 306);', self.src)   # proposed-17
        self.assertNotIn("lv_obj_set_style_text_opa(s_sub, 184, 0);", self.src)                        # full white (19 Dec)
        self.assertIn("lv_obj_set_style_text_opa(s_title_sh, SHADOW_OPA, 0);", self.src)
        self.assertIn("#define SHADOW_OPA  90", self.src)
        f = self.src[self.src.index("static void now_fill(void)"):]
        f = f[:f.index("\n}\n")]
        self.assertLess(f.index("set_text(s_title_sh, title);"), f.index("set_text(s_title, title);"))   # same tick: marquees in step
        self.assertIn("set_text(s_sub_sh, sub);", f)
        self.assertIn("hide(s_title_sh, none);", f)

    def test_volume_track_lighter(self):
        # proposed-20: a 56 px fill-style slider on a translucent track, the percent inside
        self.assertNotIn("pill_make(&s_vsl", self.src)   # gone: the ring is Controls' volume too (27 Dec)

    def test_room_label_white_26(self):
        self.assertIn("s_ctl_room = glow_line(glow_label(pg, &inter_semibold_22, 0xFFFFFF", self.src)   # proposed-20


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

    def test_speaker_rows_low_in_the_sheet(self):   # 27 Dec: the Speakers sheet's rows, ~66 px
        self.assertIn("lv_obj_t *c = ui_card_create(s_spk_list, LIST_CARD_W);", self.SRC)   # the card library
        self.assertIn("ui_card_set_height(c, SHEET_ROW_H);", self.SRC)
        self.assertIn("#define SHEET_ROW_H   66", self.SRC)
        self.assertIn("lv_obj_t *c = box(r, 38, 38, LV_RADIUS_CIRCLE, COL_GREEN);", self.SRC)   # the 38 px tick

    def test_speakers_sorted_safely(self):
        f = self.body("static void spk_fill(void)")
        self.assertIn("music_order_selected(sel, s_d->nr, ord);", f)
        self.assertIn("!s_finger_down && now_ms() - s_toggled_at > 2000", f)   # never under a finger
        self.assertIn("ui_card_set_sub(s_spk_card[r], ln);", f)     # in place otherwise
        self.assertIn("int i = room_index(s_room_names[row]);", self.body("static void room_cb("))

    def test_group_named_one_way(self):
        f = self.body("static void spk_line(const mroom_t *m, char *out, size_t n)")
        self.assertIn("music_sheet_line(m->selected, m->with, m->line, out, n);", f)   # "In this group", not its leader

    def test_recent_playing_first(self):
        self.assertIn("int k = music_playing_index(pl, s_d->nrec);", self.SRC)
        self.assertIn("memmove(&s_d->rec[1], &s_d->rec[0], sizeof(mrec_t) * k);", self.SRC)

    def test_dims_back_to_now_playing(self):
        f = self.body("bool music_doze(void)")
        self.assertIn("!(s_open ? home_wanted() : home_open_wanted())", f)
        self.assertIn("nav_close_sheets();", f)                       # the drawer, an idle chat
        self.assertIn("if (vp_open()) vp_hide_now();", f)         # the Volume panel
        self.assertIn("if (s_cur != PG_NOW) go_page(PG_NOW, 0);", f)  # Controls, Speakers, Recent
        self.assertIn("nav_open_music();", f)                         # another app, or home
        self.assertIn("talk_busy()", f)                               # not mid-conversation
        self.assertIn("void nav_close_sheets(void)", self.NAV)
        self.assertIn("s_cur = PG_NOW;   // it always opens on Now playing", self.SRC)   # waking lands there


class GradientBackdrop(unittest.TestCase):
    """Owner, 11 Dec 12:59 / 1:07 / 1:11: three glows of the cover's colours on a dark base, drawn
    smooth (LVGL's gradients banded in RGB565), from the cover itself (not the Mac's dimmed blur)."""
    src = (Path(__file__).resolve().parents[2] / "firmware/main/music.c").read_text()

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.music_region_avg.restype = ctypes.c_uint32

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def body(self, sig):
        b = self.src[self.src.index(sig):]
        return b[:b.index("\n}\n")]

    def test_no_blur_left(self):
        # the old full-size blurred picture (and the small cover background after it, gone 26 Dec)
        for gone in ("bg_big_make", "s_bgpic", "s_bg_strip", "s_vp_bg", '"bg"', "backdrops_moving", "lv_image_set_scale(bgs"):
            self.assertNotIn(gone, self.src, gone)
        self.assertIsNone(re.search(r"\bBG_N\b", self.src))

    def test_colours_from_the_cover_at_65(self):
        t = self.body("static void backdrop_tint(")
        self.assertIn("music_region_avg(px, n, 0, n / 2, 0, n / 2, BACK_PCT)", t)
        self.assertIn("#define BACK_PCT   65", self.src)
        self.assertEqual(self.src.count("backdrop_tint(s_artpic.px, ART_N);"), 1)   # the undimmed 220 px cover
        # an orange/brown cover (the candle photo, 1:11): clearly visible, ~65% of the source
        n = 16
        c565 = ((200 >> 3) << 11) | ((110 >> 2) << 5) | (40 >> 3)
        px = (ctypes.c_uint16 * (n * n))(*([c565] * (n * n)))
        v = self.lib.music_region_avg(px, n, 0, n, 0, n, 65)
        r, g, b = v >> 16, (v >> 8) & 255, v & 255
        self.assertTrue(120 <= r <= 135 and 65 <= g <= 75 and 20 <= b <= 28, (r, g, b))
        lum = lambda r, g, b: 0.2126 * r + 0.7152 * g + 0.0722 * b
        self.assertGreater(lum(r, g, b), 0.25 * lum(200, 110, 40))

    def test_no_cover_is_not_black(self):
        t = self.body("static void backdrop_tint(")
        self.assertIn(": BACK_DEF_TL;", t)
        for k in ("BACK_DEF_TL", "BACK_DEF_TR", "BACK_DEF_BOT"):
            m = re.search(rf"#define {k} +0x([0-9A-Fa-f]{{6}})", self.src)
            self.assertGreater(sum(int(m.group(1)[i:i + 2], 16) for i in (0, 2, 4)), 90, k)
        self.assertIn("backdrop_tint(NULL, 0);   // the default until a cover comes", self.src)

    def test_dithered_no_bands(self):
        f = self.lib.music_grad_tile
        w, h = 466, 8
        out = (ctypes.c_uint16 * (w * h))()
        f(ctypes.c_uint32(0x101418), ctypes.c_uint32(0x302010), out, w, h)
        # every column, averaged down the tile, lands within half a step of the true colour; LVGL's
        # own (no dither) is off by up to a whole step, in ~116 px flat bands here
        for x in range(0, w, 3):
            true_r = 0x10 + (0x30 - 0x10) * (x * 256 // (w - 1)) / 256
            got = sum((out[y * w + x] >> 11) * 8 for y in range(h)) / h
            self.assertLess(abs(got - true_r), 4.5, x)
        col = [out[y * w + 200] >> 11 for y in range(h)]
        self.assertGreater(len(set(col)) + len(set(out[y * w + 201] >> 11 for y in range(h))), 2)

    def test_band_tile_same_pixels_as_the_long_way(self):
        # 20 Dec: worked out once a row, not once a pixel (Alerts, Messages and Music open sooner): not one pixel moved
        import random
        f = self.lib.music_band_tile
        f.argtypes = [ctypes.c_uint32] * 3 + [ctypes.POINTER(ctypes.c_uint16)] + [ctypes.c_int] * 6
        f.restype = None
        bayer = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))
        rnd = random.Random(2)
        W, H, G = 466, 466, 184
        cols = [(0, 0xFFFFFF, 0), (0xFFFFFF, 0, 0xFFFFFF)] + [tuple(rnd.getrandbits(24) for _ in range(3)) for _ in range(4)]
        for l, r, b in cols:
            for y0, rows in ((0, 8), (184, 4), (320, 4), (456, 4)):
                dst = (ctypes.c_uint16 * (W * rows))()
                f(l, r, b, dst, W, rows, y0, 8, H, G)
                want = []
                for row in range(rows):
                    y, m = y0 + row + (8 - rows) // 2, 0
                    if y > G:
                        t = min((y - G) * 1024 // (H - 1 - G), 1024)
                        m = t * t * (3 * 1024 - 2 * t) // (1024 * 1024)
                    for x in range(W):
                        t, d, c = x * 256 // (W - 1), bayer[(y0 + row) & 3][x & 3], []
                        for sh in (16, 8, 0):
                            cl, cr, cb = (l >> sh) & 255, (r >> sh) & 255, (b >> sh) & 255
                            c.append(((cl * 256 + (cr - cl) * t) * (1024 - m) + cb * 256 * m) // 16384)
                        R, G2, B = (min((v + d * k) // 16, 255) for v, k in zip(c, (8, 4, 8)))
                        want.append((R >> 3) << 11 | (G2 >> 2) << 5 | B >> 3)
                self.assertEqual(list(dst), want)

    def test_bands_meet_without_a_step(self):
        # owner, 1:17: opaque bands with the glow baked in; neighbours continue smoothly
        f = self.lib.music_band_tile
        w, h, gy, bh = 466, 466, 184, 8
        def band(y, rows, bh_):
            out = (ctypes.c_uint16 * (w * rows))()
            f(ctypes.c_uint32(0x283040), ctypes.c_uint32(0x402830), ctypes.c_uint32(0x804020), out, w, rows, y, bh_, h, gy)
            return out
        def red_mean(tile, r):   # one tile row, the whole width, 8-bit
            return sum((tile[r * w + x] >> 11) * 8 for x in range(w)) / w
        means = []
        bands = [(0, gy, 8)] + [(gy + i * bh, bh, 4) for i in range((h - gy + bh - 1) // bh)]   # as music.c: 8-row top, 4-row bands
        for y, b, rows in bands:
            tile = band(y, rows, b if y else rows)  # the top: one tile repeated, no glow
            for r in range(min(b, h - y)):          # as LVGL repeats the tile down the band
                means.append(red_mean(tile, r % rows))
        self.assertEqual(len(means), h)
        quad = [sum(means[i:i + 4]) / 4 for i in range(0, h - 3, 4)]   # the dither's 4-row period, as the eye sees it
        jumps = [abs(quad[i + 1] - quad[i]) for i in range(len(quad) - 1)]
        self.assertLess(max(jumps), 4.0)            # under half a 5-bit step anywhere, band edges too
        self.assertLess(abs(means[0] - (0x28 + 0x40) / 2), 4.5)   # the top: the base only
        self.assertGreater(means[-1], 0x70)          # the bottom: the bottom colour

    def test_band_memory(self):
        # 11 Dec 1:29: 269 KB of bands left PSRAM's largest block at 112 KB; 4-row band tiles halve it
        import re as _re
        # (13 Dec: the bands moved to the shared library ui_backdrop, same numbers)
        hdr = (FW / "ui_backdrop.h").read_text()
        d = {k: int(v) for k, v in _re.findall(r"#define UI_BD_(ROWS_B|ROWS|BAND_H|GLOW_Y)\s+(\d+)", hdr)}
        d = {"BT_ROWS_B": d["ROWS_B"], "BT_ROWS": d["ROWS"], "BAND_H": d["BAND_H"], "GLOW_Y": d["GLOW_Y"]}
        self.assertEqual(d, {"BT_ROWS_B": 4, "BT_ROWS": 8, "BAND_H": 8, "GLOW_Y": 184})
        nb = (466 - d["GLOW_Y"] + d["BAND_H"] - 1) // d["BAND_H"]
        total = 466 * 2 * (d["BT_ROWS"] + nb * d["BT_ROWS_B"])
        self.assertLess(total, 145 * 1024, total)
        self.assertEqual(d["BT_ROWS_B"] % 4, 0)    # whole dither periods, so a repeated tile keeps the pattern
        self.assertEqual(d["BAND_H"] % d["BT_ROWS_B"], 0)

    def test_open_close_reopen_returns_the_bands(self):
        # every band allocated on open is freed on close, and made again (once) on the next open:
        # a reopen costs what the first open did
        tint = self.body("static void backdrop_tint(")
        free = self.body("static void bands_free(void)")
        lib = (FW / "ui_backdrop.c").read_text()   # 13 Dec: the bands are the shared library's
        self.assertIn("ui_backdrop_set(&s_bd, tl, tr, bot, 0)", tint)
        self.assertIn("if (!b->tile[i] && !(b->tile[i] = heap_caps_malloc(", lib)   # only what's missing
        self.assertIn("ui_backdrop_free(&s_bd);", free)
        self.assertIn("heap_caps_free(b->tile[i]);", lib)
        self.assertIn("b->tile[i] = NULL;", lib)
        self.assertIn("lv_image_cache_drop(&b->dsc[i]);", lib)
        self.assertIn("bands_free();", self.body("void music_hidden(void)"))
        self.assertIn("if (!ui_backdrop_ready(&s_bd)) backdrop_tint(NULL, 0);", self.body("void music_shown(void)"))
        self.assertIn("PSRAM free", self.body("void music_shown(void)"))      # logged at each open
        self.assertIn("PSRAM free", self.body("void music_hidden(void)"))     # and close

    def test_opaque_and_static(self):
        # no see-through layer over the screen (a full blend every swiped frame: 15 fps, 1:17)
        for gone in ("ARGB8888", "music_glow_tile", "s_gl_img", "bg_opa(s_glow"):
            self.assertNotIn(gone, self.src, gone)
        lib = (FW / "ui_backdrop.c").read_text()   # 13 Dec: drawn by the shared library, still opaque and unscaled
        self.assertIn("ui_backdrop_create(&s_bd, par, PAGE_W)", self.body("static void glow_init("))
        self.assertIn(".cf = LV_COLOR_FORMAT_RGB565", lib)
        self.assertNotIn("lv_image_set_scale", lib)
        self.assertIn("bands_free();", self.body("void music_hidden(void)"))       # Pals gets the room back
        self.assertIn("if (!ui_backdrop_ready(&s_bd)) backdrop_tint(NULL, 0);", self.body("void music_shown(void)"))

    def test_cache_keeps_one(self):
        self.assertIn("#define PC_KEEP  1 ", self.src)
        self.assertIn("#define PC_CAP   PC_KEEP", self.src)

    def test_twenty_track_changes_stay_bounded(self):
        # 11 Dec 12:51: the largest PSRAM block fell 376 -> 328 -> 232 KB over track changes. Each
        # change puts the old cover in the cache (pic_keep -> pc_put -> music_pc_slot); what's held
        # must stop growing: the cover on screen plus PC_CAP kept, no more
        cap = 1
        kind = (ctypes.c_int * cap)()
        used = (ctypes.c_int64 * cap)()
        self.lib.music_pc_slot.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int]
        allocs = 0
        for track in range(20):
            allocs += 1      # this track's cover arrives and goes on screen
            k = self.lib.music_pc_slot(kind, used, cap, 220, 1)   # the last one off it, into the cache
            if track > 0:
                if k < 0:
                    allocs -= 1          # no slot: freed
                else:
                    if kind[k]:
                        allocs -= 1      # the oldest kept one goes
                    kind[k] = 220
                    used[k] = track
            self.assertLessEqual(allocs, 1 + cap, track)   # on screen + kept: never more
        self.assertEqual(allocs, 1 + cap)


class VolumeFinger(unittest.TestCase):
    """Owner, 11 Dec 1:07: swipes on the Volume panel changed volumes by accident."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.music_vol_gesture.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_bool, ctypes.c_bool, ctypes.c_int]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    WAIT, VERTICAL, VOLUME, CLOSE, PAGE, IGNORE = range(6)

    def g(self, dx, dy, vp=True, row=True, x0=200):
        return self.lib.music_vol_gesture(dx, dy, vp, row, x0)

    def test_vertical_swipe_over_a_slider_is_no_volume(self):
        self.assertEqual(self.g(3, -40), self.VERTICAL)
        self.assertEqual(self.g(-12, 30), self.VERTICAL)
        self.assertEqual(self.g(0, -40, vp=False), self.VERTICAL)   # the Controls row: the drawer, not volume

    def test_tap_is_no_volume(self):
        self.assertEqual(self.g(4, 5), self.WAIT)
        self.assertEqual(self.lib.music_vol_drag(37, 0, 210), 37)    # no movement: unchanged (no jump)

    def test_sideways_on_a_row_moves_from_the_knob(self):
        self.assertEqual(self.g(-30, 4), self.VOLUME)
        self.assertEqual(self.g(30, 4), self.VOLUME)
        self.assertEqual(self.lib.music_vol_drag(40, 105, 210), 90)
        self.assertEqual(self.lib.music_vol_drag(40, -21, 210), 30)
        self.assertEqual(self.lib.music_vol_drag(95, 300, 210), 100)

    def test_swipe_right_from_a_gutter_closes(self):
        self.assertEqual(self.g(40, 5, row=False, x0=80), self.CLOSE)
        self.assertEqual(self.g(-40, 5, row=False, x0=420), self.IGNORE)

    def test_swipe_right_from_a_row_does_not_close(self):
        self.assertEqual(self.g(40, 5, row=True, x0=200), self.VOLUME)

    def test_left_edge_closes_off_the_sliders(self):   # 27 Dec: a drag begun on a slider never closes
        self.assertEqual(self.g(40, 5, row=False, x0=20), self.CLOSE)
        self.assertEqual(self.g(40, 5, row=True, x0=20), self.VOLUME)

    def test_controls_page(self):
        self.assertEqual(self.g(40, 5, vp=False, row=True), self.VOLUME)
        self.assertEqual(self.g(-40, 5, vp=False, row=False), self.PAGE)




class BatteryDark(unittest.TestCase):
    """Owner, 11 Dec 1:22: on battery the screen goes fully dark with the green dot even while
    Sonos plays; plugged in it dozes dimmed on Now playing; waking lands on Now playing."""
    MAIN = (FW / "main.c").read_text()
    SRC = (FW / "music.c").read_text()

    def body(self, src, sig):
        b = src[src.index(sig):]
        return b[:b.index("\n}\n")]

    def test_battery_and_playing_goes_dark_with_the_dot(self):
        m = self.body(self.MAIN, "static void screen_maybe_sleep(bool busy)")
        dark = m[m.index("} else if (REST_ONLY == 0 && s_on_battery && s_screen == SCREEN_DOZING"):]
        self.assertIn("REST_ZZZ_SEC", dark)
        self.assertIn("rest_dot();", dark)                  # the green dot
        self.assertNotIn("music", dark)                         # nothing about Music holds it back
        busy = self.MAIN[self.MAIN.index("screen_maybe_sleep(audio_note_active()"):][:200]
        self.assertNotIn("music", busy)                         # playing music isn't "busy"
        t = self.body(self.SRC, "void music_tick(void)")
        self.assertLess(t.index("if (app_screen_dark()) return;"), t.index("nav_open_music();"))   # dark: no opening,
        self.assertLess(t.index("if (app_screen_dark()) return;"), t.index("take_pics();"))        # no redrawing
        self.assertIn("bool app_screen_dark(void) { return s_screen == SCREEN_OFF; }", self.MAIN)
        self.assertNotIn("screen_wake", self.SRC)
        self.assertNotIn("lv_display_trigger_activity", self.SRC)

    def test_plugged_in_and_playing_dozes_on_now_playing(self):
        m = self.body(self.MAIN, "static void screen_maybe_sleep(bool busy)")
        doze = m[:m.index("} else if (REST_ONLY == 0 && s_on_battery && s_screen == SCREEN_DOZING")]
        self.assertIn("if (!music_doze() && !nav_chat_open()) nav_home();", doze)
        self.assertNotIn("bsp_display_backlight_off();", m)    # plugged in rests like on battery (17 Dec 4:34 PM)

    def test_waking_on_battery_while_playing_lands_on_now_playing(self):
        self.assertIn("music_on_wake();", self.MAIN)
        self.assertIn('s_want_open = true;', self.SRC)
        self.assertIn("s_cur = PG_NOW;   // it always opens on Now playing", self.SRC)
        self.assertIn("if (s_cur != PG_NOW) go_page(PG_NOW, 0);", self.body(self.SRC, "bool music_doze(void)"))


class IdleReturnKeepsMusic(unittest.TestCase):
    """11 Dec 1:29: the idle return closed Music and it reopened 130 ms later as home, costing
    ~560 KB for a moment (largest block 112 KB). With Sonos playing Music stays and goes to Now playing."""
    NAV = (FW / "nav.c").read_text()
    SRC = (FW / "music.c").read_text()

    def body(self, src, sig):
        b = src[src.index(sig):]
        return b[:b.index("\n}\n")]

    def test_idle_return_goes_to_now_playing_not_closed(self):
        tick = self.body(self.NAV, "static void screens_idle_tick(void)")
        self.assertIn("if (music_up_home()) music_to_now();", tick)
        self.assertIn("else if (s_panel) go(s_home", tick)
        so = self.body(self.NAV, "static bool screens_open(void)")
        self.assertIn("(s_panel && !(music_up_home() && !music_off_now()))", so)   # on another page: back to Now playing

    def test_music_wants_home_when_playing_even_before_its_tick(self):
        # nav_tick runs before music_tick: home_wanted() is asked directly, not only s_as_home
        self.assertIn("bool music_wants_home(void) { return s_d && s_open && (s_as_home || home_wanted()); }", self.SRC)
        to_now = self.body(self.SRC, "void music_to_now(void)")
        self.assertIn("vp_hide_now();", to_now)
        self.assertIn("go_page(PG_NOW, 0);", to_now)
        self.assertNotIn("nav_home", to_now)
        self.assertNotIn("music_hidden", to_now)


class FlatWhenMemoryShort(unittest.TestCase):
    """Owner's card, 13 Dec: Music opened by itself with the gradient bands left 15 KB of PSRAM.
    Short of room, the backdrop is one flat colour from the cover instead."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.music_bands_fit.restype = ctypes.c_bool
        cls.lib.music_bands_fit.argtypes = [ctypes.c_size_t] * 3
        cls.lib.music_mix3.restype = ctypes.c_uint32
        cls.lib.music_mix3.argtypes = [ctypes.c_uint32] * 3

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_fit(self):
        K = 1024
        self.assertTrue(self.lib.music_bands_fit(706 * K, 138 * K, 300 * K))    # an ordinary boot
        self.assertFalse(self.lib.music_bands_fit(289 * K, 138 * K, 300 * K))   # 13 Dec: talk stills in
        self.assertTrue(self.lib.music_bands_fit(438 * K, 138 * K, 300 * K))    # exactly enough

    def test_mix(self):
        self.assertEqual(self.lib.music_mix3(0x300000, 0x003000, 0x000030), 0x101010)

    def test_used_before_the_bands(self):
        src = (FW / "music.c").read_text()
        t = src[src.index("static void backdrop_tint("):]
        t = t[:t.index("\n}\n")]
        self.assertIn("music_bands_fit(free_now, all, BANDS_FLOOR)", t)
        self.assertLess(t.index("music_bands_fit("), t.index("ui_backdrop_set("))
        self.assertIn('"backdrop: flat colour', t)
        self.assertIn("#define BANDS_FLOOR (300 * 1024)", src)


class HomeOnlyForMusic(unittest.TestCase):
    """Owner, 12 Dec 9:47 PM: "I need some way to quit Sonos ... not playing music and it's
    appearing. And can't be swiped away." """
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "music_logic.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c")], check=True)
        L = cls.lib = ctypes.CDLL(str(so))
        L.music_paused_since.restype = ctypes.c_int64
        L.music_paused_since.argtypes = [ctypes.c_int64, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int64]
        L.music_snooze_update.restype = ctypes.c_bool
        L.music_snooze_update.argtypes = [ctypes.c_void_p, ctypes.c_bool, ctypes.c_char_p]
        L.music_snooze_start.argtypes = [ctypes.c_void_p, ctypes.c_bool, ctypes.c_char_p]
        L.music_home_is_music.restype = ctypes.c_bool
        L.music_home_is_music.argtypes = [ctypes.c_char_p, ctypes.c_int64]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_paused_counts_from_the_real_pause_once(self):
        f = self.lib.music_paused_since
        self.assertEqual(f(-1, b"", b"paused", 1000), -1)            # found paused at boot: no 5 minutes
        self.assertEqual(f(-1, b"stopped", b"paused", 1000), -1)
        since = f(-1, b"playing", b"paused", 1000)                   # paused here, after playing
        self.assertEqual(since, 1000)
        for t, st in ((4000, b"paused"), (7000, b""), (10000, b"stopped"), (13000, b"paused")):
            since = f(since, b"paused", st, t)       # failed polls and glitches don't restart it
        self.assertEqual(since, 1000)
        self.assertFalse(self.lib.music_home_is_music(b"paused", 1000 + 5 * 60 * 1000 + 1 - since))
        self.assertEqual(f(since, b"paused", b"playing", 20000), -1)

    def test_leaving_music_snoozes_until_new_music(self):
        z = ctypes.create_string_buffer(128)
        up = lambda playing, what: self.lib.music_snooze_update(z, playing, what)
        self.lib.music_snooze_start(z, True, b"Kitchen|Piano Christmas")
        self.assertFalse(up(True, b"Kitchen|Piano Christmas"))    # the same music: Music stays away
        self.assertTrue(up(True, b"Kitchen|Lofi Christmas"))      # other music: home again
        self.lib.music_snooze_start(z, True, b"Kitchen|Piano Christmas")
        self.assertFalse(up(False, b"Kitchen|Piano Christmas"))   # stopped...
        self.assertTrue(up(True, b"Kitchen|Piano Christmas"))     # ... and played again: home again
        self.lib.music_snooze_start(z, False, b"")                # left while nothing played
        self.assertTrue(up(True, b"Bedroom|Sleep Sounds"))

    def test_music_c_uses_the_snooze(self):
        src = (FW / "music.c").read_text()
        def body(sig):
            b = src[src.index(sig):]
            return b[:b.index("\n}\n")]
        self.assertIn("if (s_snz.on) return false;", body("static bool home_wanted(void)   //"))
        hid = body("void music_hidden(void)")
        self.assertLess(hid.index("music_snooze_start(&s_snz"), hid.index("s_open = false;"))   # left while home
        self.assertIn("if (s_d && home_wanted())", hid)
        self.assertIn("s_snz.on = false;", body("void music_shown(void)"))                    # opened by hand
        tick = body("void music_tick(void)")
        self.assertLess(tick.index("if (s_snz.on) s_want_open = false;"), tick.index("if (s_want_open ||"))
        self.assertEqual(tick.count("snooze_check();"), 2)                                    # open and closed
        self.assertEqual(tick.count("music_paused_since(s_paused_since, s_prev_state, s_d->now.state, now_ms());"), 2)
        self.assertNotIn("else if (s_paused_since < 0) s_paused_since = now_ms();", src)
        self.assertIn('s_d->now.container : s_d->now.title', body("static void snooze_what(char *w, size_t n)   //"))   # playlist, not track


class SwipeStaysSmooth(unittest.TestCase):
    """Owner's test sheet #74 (12 Dec): Music swipes "still a bit jerky"."""
    SRC = (FW / "music.c").read_text()

    def body(self, sig):
        b = self.SRC[self.SRC.index(sig):]
        return b[:b.index("\n}\n")]

    def test_nothing_rebuilt_while_moving(self):
        t = self.body("void music_tick(void)")
        gate = t.index("if (s_panel && s_open && music_moving()) return;")
        self.assertLess(gate, t.index("take_pics();"))      # the bands and art
        self.assertLess(gate, t.index("rec_fill();"))       # the Recent cards
        self.assertLess(gate, t.index("now_fill();"))
        self.assertLess(t.index("nav_open_music();"), gate) # opening as home isn't held up
        m = self.body("static bool music_moving(void)")
        for k in ("s_finger_down", "gp_spring_running(&s_off)", "gp_spring_running(&s_vp_x)"):
            self.assertIn(k, m)
        self.assertIn("s_finger_down = false;", self.body("void music_hidden(void)"))   # never stuck down

    def test_real_swipes_are_timed(self):
        self.assertIn("lv_display_add_event_cb(lv_display_get_default(), swipe_frames, LV_EVENT_REFR_READY, NULL);",
                      self.body("void music_build(lv_obj_t *panel)"))
        self.assertIn('"swipe: %d frames, every %d ms, slowest %d ms, %d over 25 ms"', self.body("static void swipe_frames("))


class RecentCoversInView(unittest.TestCase):
    """13 Dec: 80 px covers fill the card's lead slot; only the cards on screen and around them
    hold one (8 x 12.8 KB), not all 16 (~205 KB)."""
    SRC = (FW / "music.c").read_text()

    def body(self, sig):
        b = self.SRC[self.SRC.index(sig):]
        return b[:b.index("\n}\n")]

    def test_at_most_eight_held(self):
        self.assertIn("#define THUMB_SLOTS 8", self.SRC)
        self.assertIn("s_artpic, s_thumb[THUMB_SLOTS];", self.SRC)
        tp = self.body("static void take_pics(void)")
        self.assertIn("int k = thumb_slot();", tp)
        self.assertIn("if (s_thumb[k].px) thumb_forget(s_thumb[k].id);", tp)   # an evicted one is asked for again later
        ts = self.body("static int thumb_slot(void)")
        self.assertLess(ts.index("!s_thumb[k].px"), ts.index("!thumb_in_view("))   # free first, then off screen

    def test_worker_asks_only_for_the_window(self):
        w = self.body("static void worker(void *arg)")
        self.assertIn("for (int i = from; i < from + THUMB_SLOTS && i < WANT_THUMBS; i++)", w)

    def test_window_follows_the_scroll(self):
        f = self.body("static void rec_follow_scroll(void)")
        self.assertIn("lv_obj_get_scroll_y(s_rec_list)", f)
        self.assertIn("(UI_CARD_H + UI_CARD_GAP)", f)
        self.assertIn("rec_follow_scroll();", self.body("void music_tick(void)"))
        self.assertIn("s_rec_from = 0;", self.body("void music_shown(void)"))


class OpensOnlyForPlaying(unittest.TestCase):
    """Owner, 13 Dec 10:14 PM: "music is still loading by default, though nothing is playing".
    A group paused hours ago gave 5 'paused' minutes from every boot; opening now takes music
    playing right now, paused only keeps Music up once open."""
    SRC = (FW / "music.c").read_text()

    def body(self, sig):
        b = self.SRC[self.SRC.index(sig):]
        return b[:b.index("\n}\n")]

    def test_open_needs_playing(self):
        f = self.body("static bool home_open_wanted(void)\n{")
        self.assertIn("music_home_open(n->state, n->transport, others, s_snz.on, &why)", f)
        t = self.body("void music_tick(void)")
        self.assertIn("if (s_want_open || (home && !talk_busy() && home_open_wanted())) {", t)
        self.assertIn("!(s_open ? home_wanted() : home_open_wanted())", self.body("bool music_doze(void)"))

    def test_paused_still_keeps_it_open(self):
        t = self.body("void music_tick(void)")
        self.assertIn("} else if (s_open && s_as_home && !home_wanted()", t)   # staying uses the paused minutes


class HomeOpenScenarios(unittest.TestCase):
    """13 Dec 10:14 PM: music paused, yet Music opened as home at every boot."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c")], check=True)
        L = cls.lib = ctypes.CDLL(str(so))
        L.music_home_open.restype = ctypes.c_bool
        L.music_home_open.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_bool, ctypes.c_bool, ctypes.c_void_p]
        L.music_home_is_music.restype = ctypes.c_bool
        L.music_home_is_music.argtypes = [ctypes.c_char_p, ctypes.c_int64]
        L.music_paused_since.restype = ctypes.c_int64
        L.music_paused_since.argtypes = [ctypes.c_int64, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int64]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def opens(self, state, transport=b"", others=False, snoozed=False):
        why = ctypes.c_char_p()
        r = self.lib.music_home_open(state, transport, others, snoozed, ctypes.byref(why))
        return r, why.value.decode()

    def test_paused_at_boot_no_open(self):
        self.assertEqual(self.opens(b"paused", b"PAUSED_PLAYBACK"), (False, "paused"))
        since = self.lib.music_paused_since(-1, b"", b"paused", 1000)     # first answer after boot
        self.assertFalse(self.lib.music_home_is_music(b"paused", -1 if since < 0 else 0))

    def test_stopped_no_open(self):
        self.assertEqual(self.opens(b"stopped", b"STOPPED")[0], False)

    def test_tv_no_open(self):
        # the direct path reads a TV or line-in as "stopped" (sp_is_music); its transport says PLAYING
        self.assertEqual(self.opens(b"stopped", b"PLAYING")[0], False)

    def test_transitioning_no_open(self):
        self.assertEqual(self.opens(b"playing", b"TRANSITIONING"), (False, "transitioning"))

    def test_playing_music_opens(self):
        self.assertEqual(self.opens(b"playing", b"PLAYING"), (True, "playing"))
        self.assertEqual(self.opens(b"playing", b""), (True, "playing"))       # the bridge sends no transport
        self.assertEqual(self.opens(b"playing", b"PLAYING", snoozed=True)[0], False)

    def test_paused_while_home_stays_five_minutes(self):
        since = self.lib.music_paused_since(-1, b"playing", b"paused", 0)
        self.assertTrue(self.lib.music_home_is_music(b"paused", 4 * 60 * 1000 - since))
        self.assertFalse(self.lib.music_home_is_music(b"paused", 5 * 60 * 1000 + 1 - since))
        self.assertFalse(self.opens(b"paused")[0])                            # and never opens it

    def test_firmware_uses_it(self):
        src = (FW / "music.c").read_text()
        self.assertIn("music_home_open(n->state, n->transport, others, s_snz.on, &why)", src)
        self.assertIn('"home check: %s state=%s uri=%s -> %s (%s)"', src)
        self.assertIn("(!asked || home_open_wanted())", src)                  # a wake checked the same way
        d = (FW / "sonos_direct.c").read_text()
        self.assertIn('jkv(&b, "transport", st);', d)


class RecentBiggerCovers(unittest.TestCase):
    """Owner, 13 Dec: larger Recent covers with space before the text."""
    SRC = (FW / "music.c").read_text()

    def test_layout(self):
        self.assertIn("ui_card_set_lead(c, THUMB_INSET + THUMB_N + THUMB_GAP);", self.SRC)
        self.assertIn("#define THUMB_INSET 14", self.SRC)
        self.assertEqual(14 + 92 + 16, 122)
        self.assertIn("#define THUMB_GAP 16", self.SRC)
        self.assertEqual(8 + 92 + 8, 108)                       # 8 px above and below in the card
        self.assertEqual(self.SRC.count("LV_ALIGN_LEFT_MID, THUMB_INSET, 0);"), 2)

    def test_card_library_keeps_others(self):
        c = (FW / "ui_card.c").read_text()
        b = c[c.index("void ui_card_set_lead("):]
        b = b[:b.index("\n}\n")]
        self.assertIn("int trail = cw - lv_obj_get_style_width(lead, 0) - UI_CARD_PAD - lv_obj_get_style_width(col, 0);", b)
        self.assertIn("#define UI_CARD_LEAD   80", (FW / "ui_card.h").read_text())   # alerts, Speakers unchanged

    def test_bridge_serves_92(self):
        src = (FW.parent.parent / "companion" / "puffs_sonos.py").read_text()
        self.assertIn('"92": (92, 0, 1.0)', src)


class VolumePanelIOS(unittest.TestCase):
    """The Volume panel, Controls' volume (iOS redesign, owner 13 Dec): fill-style pill sliders, the
    name two-tone through a clip that is the fill, the percent only while a finger drags. The real
    pill_show / pill_now / pill_held, compiled against a stand-in for LVGL."""
    SRC = (FW / "music.c").read_text()
    STUB = r"""
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
typedef struct lv_obj_t { int w, outline; bool hidden; char text[16]; } lv_obj_t;
static int lv_obj_get_style_width(lv_obj_t *o, int p) { (void)p; return o->w; }
static void lv_obj_set_width(lv_obj_t *o, int w) { o->w = w; }
static void lv_obj_set_style_outline_width(lv_obj_t *o, int w, int p) { (void)p; o->outline = w; }
static void set_text(lv_obj_t *l, const char *t) { snprintf(l->text, sizeof(l->text), "%s", t); }
static void hide(lv_obj_t *o, bool h) { o->hidden = h; }
typedef struct { lv_obj_t *pill, *fill, *pct, *pct_d; bool pct_always; char room[40]; int vol; } slider_t;
static lv_obj_t pill, fill, pct, pct_d;
static slider_t s = { &pill, &fill, &pct, &pct_d, false, "", 0 };
int music_vol_to_pos_cap(int vol, int cap);
#define VOL_CAP 25
static int slider_cap(const slider_t *x) { (void)x; return VOL_CAP; }   // a speaker's own limit, or the group's
void make(int w, bool always) { pill.w = w; fill.w = 0; pill.outline = 0; s.pct_always = always; pct.hidden = pct_d.hidden = !always; }
int fill_w(void) { return fill.w; }
int ring(void) { return pill.outline; }
int pct_shown(void) { return !pct.hidden && !pct_d.hidden; }
const char *pct_text(void) { return pct.text; }
const char *pct_d_text(void) { return pct_d.text; }
"""

    @classmethod
    def setUpClass(cls):
        def fn(sig):
            b = cls.SRC[cls.SRC.index(sig):]
            return b[:b.index("\n}\n") + 3]
        src = cls.STUB + "".join(fn(f) for f in ("static void pill_show(", "static int pill_now(", "static void pill_held("))
        src += "void show(int v) { pill_show(&s, v); }\nint now(void) { return pill_now(&s); }\nvoid held(int on) { pill_held(&s, on); }\n"
        cls.tmp = tempfile.TemporaryDirectory()
        c, so = Path(cls.tmp.name) / "pill.c", Path(cls.tmp.name) / "pill.so"
        c.write_text(src)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(c), str(FW / "music_logic.c")], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        L.pct_text.restype = L.pct_d_text.restype = ctypes.c_char_p

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_clip_is_the_fill(self):
        # the dark copy of the name is a child of the fill, so the fill's width is the clip's
        m = self.SRC[self.SRC.index("static void pill_make("):]
        m = m[:m.index("\n}\n")]
        self.assertLess(m.index("pill_text(s->pill, s, w, icon, f, name, 0xFFFFFF, &s->pct);"),
                        m.index("s->fill = box(s->pill, 0, h, 0, 0xFFFFFF);"))       # white first, the fill over it
        self.assertIn("pill_text(s->fill, s, w, icon, f, name, PILL_DARK, &s->pct_d);", m)
        self.assertIn("lv_obj_set_style_clip_corner(s->pill, true, 0);", m)        # the pill's corners clip the fill
        self.assertIn("#define PILL_DARK 0x111111", self.SRC)
        L = self.L
        # the fill sits at the volume's place on the curve, scaled to the 25% cap (owner, 13 Dec 7:18 PM:
        # half the travel for the low part; 15 Dec: capped at 25): 5% is half the pill, 25% all of it,
        # and a volume above the cap (set in the Sonos app) shows the pill full
        for v, w in ((0, 0), (5, 140), (15, 210), (25, 280), (42, 280), (130, 280), (-5, 0)):
            L.make(280, False); L.show(v)
            self.assertEqual(L.fill_w(), w)
        L.make(280, False); L.show(42)
        self.assertEqual(L.now(), 42)                                            # the real volume, as shown
        self.assertEqual(L.pct_text(), b"42%")
        self.assertEqual(L.pct_text(), L.pct_d_text())                           # both tones say the same

    def test_percent_only_while_dragging(self):
        L = self.L
        L.make(280, False); L.show(30)
        self.assertFalse(L.pct_shown()); self.assertEqual(L.ring(), 0)          # at rest: no number, no ring
        L.held(1)
        self.assertTrue(L.pct_shown()); self.assertEqual(L.ring(), 3)           # a finger on it
        L.held(0)
        self.assertFalse(L.pct_shown()); self.assertEqual(L.ring(), 0)
        L.make(346, True); L.held(0)
        self.assertTrue(L.pct_shown())                                           # Controls: always inside
        L.make(280, True); L.show(15)                                            # a Volume panel row: always
        self.assertTrue(L.pct_shown()); self.assertEqual(L.pct_text(), b"15%")
        L.show(10)                                                               # follows the drag
        self.assertEqual(L.pct_text(), b"10%")
        L.held(1); L.held(0)
        self.assertTrue(L.pct_shown()); self.assertEqual(L.ring(), 0)
        d = self.SRC[self.SRC.index("static void drag_tick(lv_timer_t *t)"):]
        self.assertIn("pill_held(s, true);", d[:d.index("if (vp_open()) {\n                if (g == MG_CLOSE)")])  # only once it's a volume drag
        self.assertIn("pill_held(sl == -1 ? &s_vsl : &s_sl[sl], false);", d)

    def test_closes_from_the_title_or_gutters(self):
        d = self.SRC[self.SRC.index("static void drag_tick(lv_timer_t *t)"):]
        self.assertIn("else if (vp_open() && hit(s_vp_title, p, 12)) vp_show(false, 0);", d)   # a tap on the title
        self.assertIn("if (g == MG_CLOSE) {", d)                                                  # a swipe right off a gutter
        self.assertIn('label(s_vp_title, &inter_semibold_24, 0xFFFFFF, "Volume");', self.SRC)
        self.assertIn("LV_SYMBOL_DOWN", self.SRC)
        # the list is the full width (up/down in a gutter scrolls it); only a pill moves a volume
        self.assertIn("lv_obj_set_size(s_vp_list, PAGE_W, 466 - VP_LIST_Y);", self.SRC)
        self.assertIn("if (hit(s_sl[i].pill, p, 0)) { sl = i; break; }", d)

    def test_layout(self):
        self.assertIn("pill_make(s, s_vp_list, VP_COL_W, 66, 56, true, &inter_semibold_24, name, true);", self.SRC)
        self.assertIn("pill_make(s, s_vp_list, VP_COL_W, 56, 56, false, &inter_semibold_22, name, true);", self.SRC)
        self.assertIn('"ROOMS"', self.SRC)
        self.assertIn("lv_obj_set_style_pad_row(s_vp_list, 12, 0);", self.SRC)
        self.assertIn("vp_master_follow();", self.SRC)                         # "All speakers" moves along
        self.assertNotIn("transform_scale", self.SRC)


class CoverFallback(unittest.TestCase):
    """13 Dec: Now playing blank because the bridge (not restarted) didn't serve 176. A missing size
    falls back to 220, shrunk once into the cover's own buffer."""
    SRC = (FW / "music.c").read_text()

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c")], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        L.music_scale565.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p, ctypes.c_int]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def scale(self, src, sn, dn):
        a = (ctypes.c_uint16 * (sn * sn))(*src)
        b = (ctypes.c_uint16 * (dn * dn))()
        self.L.music_scale565(a, sn, b, dn)
        return list(b)

    def test_flat_colour_stays(self):
        for c in (0x0000, 0xFFFF, 0xF800, 0x07E0, 0x001F, 0x8410):
            self.assertEqual(set(self.scale([c] * 220 * 220, 220, 176)), {c})

    def test_corners_and_a_gradient(self):
        src = [((x * 31 // 219) << 11) for y in range(220) for x in range(220)]   # red ramp left to right
        out = self.scale(src, 220, 176)
        self.assertEqual(out[0] >> 11, 0)
        self.assertEqual(out[175] >> 11, 31)
        reds = [out[x] >> 11 for x in range(176)]
        self.assertEqual(reds, sorted(reds))          # still a smooth ramp, no wrap or jump

    def test_wired_in_once(self):
        w = self.SRC[self.SRC.index("static void worker(void *arg)"):]
        self.assertIn('if (!fetch_pic(want, "140", ART_N, false)) {', w)
        self.assertNotIn("fetch_pic_scaled", self.SRC)   # 20 Dec: no 97 KB second try on a link too slow for 62


class GlowOnGradientText(unittest.TestCase):
    """Owner, 13 Dec: the soft shadow on all of Music's text over the gradient."""
    SRC = (FW / "music.c").read_text()

    def test_glow_everywhere(self):
        for t in ('s_ctl_room = glow_line(glow_label(pg, &inter_semibold_22', 'glow_label(s_vp_title, &inter_semibold_24, 0xFFFFFF, "Volume");',
                  'glow_label(s_vp_list, &inter_semibold_15, 0xFFFFFF, "ROOMS");', "glow_label(l, &inter_bold_28, 0xFFFFFF, title);",
                  "glow_set(s_ctl_room, g);", "s_dots = ui_dots_create(panel, PAGES);"):
            self.assertIn(t, self.SRC)
        g = self.SRC[self.SRC.index("static lv_obj_t *glow_label("):]
        g = g[:g.index("\n}\n")]
        self.assertIn("lv_obj_set_style_text_opa(back, SHADOW_OPA, 0);", g)
        self.assertIn("lv_obj_set_pos(front, 0, -1);", g)   # the real text 1 px above its shadow


class VolumeFold(unittest.TestCase):
    """Owner, 13 Dec: closing the Volume panel folds it back into Controls' volume pill and lands on
    Controls; opening is the mirror. The panel is one object, hidden (not deleted) when it's done."""
    SRC = (FW / "music.c").read_text()

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def body(self, sig):
        b = self.SRC[self.SRC.index(sig):]
        return b[:b.index("\n}\n")]

    def fold(self, t):
        bands, po = ctypes.c_bool(), ctypes.c_int()
        self.L.music_vp_fold(t, ctypes.byref(bands), ctypes.byref(po))
        return bands.value, po.value

    def test_fold_steps(self):
        self.assertEqual(self.fold(0), (True, 255))       # the full panel, its backdrop
        self.assertEqual(self.fold(499), (True, 255))
        self.assertEqual(self.fold(500), (False, 255))    # then a plain rounded rect
        self.assertEqual(self.fold(850), (False, 128))    # fading only over the last 30%
        self.assertEqual(self.fold(1000), (False, 0))     # in the pill
        self.assertEqual(self.L.music_lerp(466, 56, 1000), 56)
        self.assertEqual(self.L.music_lerp(0, 296, 0), 0)

    def test_cheap_frames(self):
        # 13 Dec on hardware: the close ran 6 frames at 38 ms. No per-child fades, no clip_corner,
        # no layout pass; the pill's rect is a constant
        f = self.body("static void vp_fold(bool close)")
        self.assertIn("for (int i = 0; i < 3; i++) hide(kids[i], true);", f)    # list, title, fade: gone at once
        self.assertNotIn("update_layout", f)
        self.assertNotIn("clip_corner", self.body("static void vp_fold_frame(void *o, int32_t v)") + f)
        self.assertNotIn("lv_obj_set_style_opa(kids", self.body("static void vp_fold_frame(void *o, int32_t v)"))
        self.assertIn("#define VOL_PILL_Y1 (324 - 56 / 2)", self.SRC)
        self.assertIn('"vol fold: %d frames, avg %d ms, max %d ms"', self.SRC)   # timed on the device
        # the flat-colour fallback's fill survives a fold (it was put back as black)
        self.assertIn("if (!s_vp_folding) s_fold_bg = lv_obj_get_style_bg_color(s_vp, 0);", f)
        self.assertIn("lv_obj_set_style_bg_color(s_vp, s_fold_bg, 0);", self.body("static void vp_restore(bool open)"))

    def test_every_close_folds(self):
        d = self.body("static void drag_tick(lv_timer_t *t)")
        self.assertIn("else if (vp_open() && hit(s_vp_title, p, 12)) vp_show(false, 0);", d)   # title / chevron
        self.assertIn("vp_show(!ui_drag_past_half(s_vp_x, v, PAGE_W), v);", d)                 # gutter, left edge
        s = self.body("static void vp_show(bool open, float v)")
        self.assertIn("vp_fold(!open);", s)
        self.assertNotIn("go_page", s)               # stays over Controls: lands on Controls
        self.assertNotIn("go_page", self.body("static void vp_fold_done(lv_anim_t *a)"))

    def test_runs_and_finishes(self):
        f = self.body("static void vp_fold(bool close)")
        self.assertIn("lv_anim_set_duration(&an, VP_FOLD_MS);", f)
        self.assertIn("lv_anim_set_path_cb(&an, lv_anim_path_ease_out);", f)
        self.assertIn("lv_anim_set_completed_cb(&an, vp_fold_done);", f)
        self.assertIn("s_fold_pill", self.body("static void vp_fold_frame(void *o, int32_t v)"))   # toward the pill
        self.assertIn("#define VP_FOLD_MS 250", self.SRC)
        done = self.body("static void vp_fold_done(lv_anim_t *a)")
        self.assertIn("s_vp_folding = false;", done)
        self.assertIn("vp_restore(!s_fold_close);", done)
        r = self.body("static void vp_restore(bool open)")
        self.assertIn("hide(s_vp, !open);", r)
        for fn in ("static void vp_fold(bool close)", "static void vp_fold_frame(void *o, int32_t v)",
                   "static void vp_fold_done(lv_anim_t *a)", "static void vp_restore(bool open)"):
            b = self.body(fn)
            self.assertNotIn("_create(", b, fn)          # nothing made while folding: nothing to leak
            self.assertNotIn("transform_scale", b, fn)   # geometry, not a scaled layer
            self.assertNotIn("opa_layered", b, fn)
        self.assertIn("|| s_vp_folding;", self.body("static bool music_moving(void)"))   # no rebuilds mid-fold

    def test_idle_closes_without_motion(self):
        self.assertIn("if (vp_open()) vp_hide_now();", self.body("void music_to_now(void)"))
        self.assertIn("if (vp_open()) vp_hide_now();", self.body("bool music_doze(void)"))


class VolumeCurve(unittest.TestCase):
    """Owner, 13 Dec 7:18 PM: finer steps under 20% (most listening), coarser 20-100%. Half of a
    slider's travel is 0-20%; the drag moves in travel and sends the real volume."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_curve(self):
        L = self.L
        self.assertEqual((L.music_pos_to_vol(0), L.music_pos_to_vol(50), L.music_pos_to_vol(100)), (0, 20, 100))
        self.assertEqual((L.music_vol_to_pos(0), L.music_vol_to_pos(20), L.music_vol_to_pos(100)), (0, 50, 100))
        vols = [L.music_pos_to_vol(p) for p in range(101)]
        self.assertEqual(vols, sorted(vols))                       # never goes back
        self.assertEqual(len(set(vols[:51])), 21)                  # every step 0..20 reachable
        for v in range(21):
            self.assertEqual(L.music_pos_to_vol(L.music_vol_to_pos(v)), v)   # round trip: every step under 20
        pos = [L.music_vol_to_pos(v) for v in range(101)]
        self.assertEqual(pos, sorted(pos))
        for v in range(21, 101):   # above 20: 80 steps in half the travel, so within one step
            self.assertLessEqual(abs(L.music_pos_to_vol(L.music_vol_to_pos(v)) - v), 1)
        self.assertEqual((L.music_pos_to_vol(-3), L.music_pos_to_vol(140)), (0, 100))

    def test_wired_in(self):
        m = (FW / "music.c").read_text()
        self.assertIn("int v = v_now = music_pos_to_vol_cap(pos, slider_cap(s));", m)   # the curve, scaled to its limit
        self.assertIn("v_start = music_vol_to_pos_cap(v_now, slider_cap(s));", m)
        self.assertIn("lv_obj_set_width(s->fill, lv_obj_get_style_width(s->pill, 0) * music_vol_to_pos_cap(v, slider_cap(s)) / 100);", m)
        self.assertNotIn("audio_volume_floor", m)  # the keychain's 10% floor is not applied to Sonos


class SpeakersWhite(unittest.TestCase):
    def test_white(self):
        m = (FW / "music.c").read_text()
        self.assertIn("glow_label(l, &inter_semibold_17, 0xFFFFFF, subtitle)", m)
        self.assertIn("lv_obj_set_style_text_color(ui_card_sub_label(c), lv_color_hex(0xFFFFFF), 0);", m)


class ChatMusicCard(unittest.TestCase):
    """The chat's music card (16 Dec, mockup spotify-card.png): a 120 px ui_card with a 92 px cover,
    the song, the artist, "Spotify · Bedroom + 5", a progress line and a 52 px play/pause."""
    SRC = (FW / "music.c").read_text()

    def card(self):
        b = self.SRC[self.SRC.index("lv_obj_t *music_card_create("):]
        return b[:b.index("\n}\n")]

    def test_layout(self):
        s, c = self.SRC, self.card()
        for d in ("#define MC_H      120", "#define MC_INSET  14", "#define MC_COVER  CARD_N", "#define MC_GAP    16",
                  "#define MC_BTN    52", "#define MC_BAR    4", "#define MC_DOT    9", "#define CARD_N  92"):
            self.assertIn(d, s)
        self.assertIn('fetch_pic(s_ccw[i].id, "92", CARD_N, true)', s)               # the 92 px art the Recent covers use
        self.assertIn("ui_card_create(parent, MC_W);", c)                     # the shared card
        self.assertIn("ui_card_set_height(c, MC_H);", c)
        self.assertIn("ui_card_set_lead(c, MC_INSET + MC_COVER + MC_GAP);", c)
        self.assertIn("ui_card_set_trail(c, MC_BTN + MC_INSET);", c)
        self.assertIn("lv_obj_set_style_radius(img, 18, 0);", c)
        self.assertIn("lv_label_set_long_mode(ui_card_main_label(c), LV_LABEL_LONG_SCROLL_CIRCULAR);", c)
        self.assertIn("lv_obj_set_style_text_font(sub, &inter_regular_21, 0);", c)
        self.assertIn('snprintf(where, sizeof(where), "%s%s%s", svc, *svc ? " \\xC2\\xB7 " : "", rooms);', c)
        self.assertIn("lv_obj_set_style_bg_opa(bar, 46, 0);", c)               # white on 18% white
        self.assertIn("#define COL_SPOTIFY_DOT 0x1ED760", s)
        self.assertIn("ui_press_add_halo(b);", c)
        self.assertIn('const char *artist = JSTR("artist", JSTR("line", ""));', c)   # cards saved before still show

    def test_play_pause_toggles_its_group(self):
        b = self.SRC[self.SRC.index("static void mc_btn_cb("):]
        b = b[:b.index("\n}\n")]
        self.assertIn('if (room && *room && strncmp(room, s_d->now.room, sizeof(s_d->now.room))) post_job(J_ROOM, "select", room);', b)
        self.assertIn('post_job(J_ACT, "toggle", NULL);', b)
        self.assertLess(b.index("J_ROOM"), b.index("J_ACT"))                  # its group first, then Play/Pause

    def test_tap_opens_now_playing(self):
        b = self.SRC[self.SRC.index("static void card_cb("):]
        b = b[:b.index("\n}\n")]
        self.assertIn("nav_open_music();", b)
        self.assertIn("if (s_open && s_cur != PG_NOW) go_page(PG_NOW, 0);", b)

    def test_newest_card_follows_the_speakers(self):
        t = self.SRC[self.SRC.index("void music_tick(void)"):]
        t = t[:t.index("\n}\n")]
        self.assertEqual(t.count("mc_follow();"), 2)                          # panel open or closed
        self.assertIn("if (s_mc.card && s_mc.playing && now_ms() - s_mc.drawn > 1000) mc_bar();", t)
        f = self.SRC[self.SRC.index("static void mc_follow(void)   //"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY", f)
        self.assertIn("post_job(J_CARD, NULL, n->art);", f)                   # a new song: its cover

    def test_progress(self):
        tmp = tempfile.TemporaryDirectory()
        so = Path(tmp.name) / "p.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c")], check=True)
        L = ctypes.CDLL(str(so))
        f = L.music_progress_px
        f.argtypes = [ctypes.c_longlong, ctypes.c_longlong, ctypes.c_int]
        self.assertEqual([f(0, 200000, 160), f(100000, 200000, 160), f(250000, 200000, 160), f(5000, 0, 160)],
                         [0, 80, 160, 0])
        tmp.cleanup()

    def test_ui_card_height_and_sub(self):
        h = (FW / "ui_card.h").read_text()
        self.assertIn("void ui_card_set_height(lv_obj_t *card, int h);", h)
        self.assertIn("lv_obj_t *ui_card_sub_label(lv_obj_t *card);", h)


class ChatCardCentred(unittest.TestCase):
    """Owner, 16 Dec 9:36 photo: the chat's Sonos card sat at the row's left edge, its cover cut by the
    round glass and its right side short. Centred in the 466 px card row: its middle at x 233."""
    def test_centre(self):
        root = Path(__file__).resolve().parents[2] / "firmware" / "main"
        m = (root / "music.c").read_text()
        body = m[m.index("lv_obj_t *music_card_create(lv_obj_t *parent, const char *json)"):]
        body = body[:body.index("\n}\n")]
        self.assertIn("lv_obj_align(c, LV_ALIGN_CENTER, 0, 0);", body)
        self.assertNotIn("lv_obj_align(c, LV_ALIGN_LEFT_MID", body)
        w = int(re.search(r"#define MC_W\s+(\d+)", m).group(1))
        nav = (root / "nav.c").read_text()
        row = int(re.search(r"#define CHAT_LIST_W\s+(\d+)", nav).group(1))
        self.assertIn("kind == KIND_CARD ? CHAT_LIST_W", nav)   # the card's row spans the list
        self.assertIn("lv_obj_set_style_pad_left(s_chat_list, 0, 0);", nav)
        self.assertEqual((row - w) // 2 + w // 2, 233)


class ChatCardCover(unittest.TestCase):
    """16 Dec: the chat card showed its note glyph. Its cover is asked for whether Music is open or
    not, asked again (after the answer) when that fails, falls back to the 220 shrunk to 92, and the
    card's own copy is freed with the card."""
    SRC = (FW / "music.c").read_text()
    STUB = r"""
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#define CARD_N 92
#define TAG "t"
#define ESP_LOGI(tag, fmt, ...) do { snprintf(last_log, sizeof(last_log), fmt, __VA_ARGS__); } while (0)
char last_log[160];
static int64_t clock_ms;
static int64_t now_ms(void) { return clock_ms; }
static bool busy;
static bool talk_busy(void) { return busy; }
static int ok92, ok220;
char calls[400];
static bool fetch_pic(const char *id, const char *size, int n, bool card)
{ char b[64]; snprintf(b, sizeof(b), "%s:%s:%d:%d;", id, size, n, card); strcat(calls, b); return ok92; }
void set(int a, int b, int bz, long long t) { ok92 = a; ok220 = b; busy = bz; clock_ms = t; calls[0] = 0; }
const char *got(void) { return calls; }
const char *log_line(void) { return last_log; }
"""

    @classmethod
    def setUpClass(cls):
        def fn(sig):
            b = cls.SRC[cls.SRC.index(sig):]
            return b[:b.index("\n}\n") + 3]
        s = cls.SRC
        defs = s[s.index("#define CC_WANT  4"):s.index("static void cc_want(")]
        src = cls.STUB + defs + fn("static void cc_want(") + fn("static void cc_fetch_due(void)")
        src += "void want(const char *id) { cc_want(id); }\nvoid due(void) { cc_fetch_due(); }\n"
        cls.tmp = tempfile.TemporaryDirectory()
        c, so = Path(cls.tmp.name) / "cc.c", Path(cls.tmp.name) / "cc.so"
        c.write_text(src)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(c)], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        L.got.restype = L.log_line.restype = ctypes.c_char_p
        L.set.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_longlong]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_fetched_with_music_closed(self):
        L = self.L
        L.set(1, 0, 0, 1000); L.want(b"abc"); L.due()
        self.assertEqual(L.got(), b"abc:92:92:1;")                          # the 92, into the card's inbox
        self.assertEqual(L.log_line(), b"chat card: cover abc fetch ok (try 1)")
        L.set(1, 0, 0, 2000); L.due()
        self.assertEqual(L.got(), b"")                                      # done: not asked again
        w = self.SRC[self.SRC.index("static void worker(void *arg)"):]
        w = w[:w.index("if (!s_open) continue;")]                         # before the "Music open" gate
        self.assertIn("if (!got_job) cc_fetch_due();", w)
        self.assertIn("cc_want(j.v);", w)

    def test_fallback_and_retries(self):
        L = self.L
        L.set(0, 0, 0, 1000); L.want(b"r1"); L.due()
        self.assertIn(b"fetch fail (try 1)", L.log_line())
        L.set(1, 0, 1, 9000); L.due()
        self.assertEqual(L.got(), b"")                                      # a retry waits for the answer
        L.set(1, 0, 0, 3000); L.due()
        self.assertEqual(L.got(), b"")                                      # and for its time
        L.set(1, 0, 0, 5000); L.due()
        self.assertEqual(L.got(), b"r1:92:92:1;")
        L.set(0, 0, 0, 0); L.want(b"g1")
        for t in (0, 10000, 30000, 60000, 100000):
            L.set(0, 0, 0, t); L.due()
        L.set(1, 0, 0, 200000); L.due()
        self.assertEqual(L.got(), b"")                                      # given up after 4 tries

    def test_card_owns_and_frees_its_cover(self):
        c = self.SRC[self.SRC.index("lv_obj_t *music_card_create("):]
        c = c[:c.index("\n}\n")]
        self.assertIn("lv_obj_add_event_cb(img, card_img_deleted, LV_EVENT_DELETE, cp);", c)   # gone with the row
        d = self.SRC[self.SRC.index("static void card_img_deleted("):]
        d = d[:d.index("\n}\n")]
        self.assertIn("heap_caps_free(cp->px);", d)
        self.assertIn("lv_image_cache_drop(&cp->dsc);", d)
        t = self.SRC[self.SRC.index("static void take_pics(void)"):]
        self.assertIn("memcpy(cp->px, p.px, CARD_N * CARD_N * 2);", t[:t.index("\n}\n")])   # its own copy


class MusicTextWhite(unittest.TestCase):
    """Owner, 16 Dec 5:47 PM: Music's grey text is hard to see; make it white. Only Music's own
    labels: ui_card's shared sub colour (Alerts) stays."""
    SRC = (FW / "music.c").read_text()

    def test_no_grey_text(self):
        for m in re.finditer(r"label\([^,]+, &inter_\w+, (\w+),", self.SRC):
            self.assertNotIn(m.group(1), ("COL_GREY", "UI_CARD_SUB_COL"), m.group(0))   # every Inter label
        self.assertEqual(self.SRC.count("lv_obj_set_style_text_color(ui_card_sub_label("), 2)   # Recent, Speakers
        self.assertIn("lv_obj_set_style_text_color(sub, lv_color_hex(0xFFFFFF), 0);", self.SRC)   # chat card artist
        self.assertIn("#define UI_CARD_SUB_COL  0xB4B4B9", (FW / "ui_card.h").read_text())       # the library's own grey stays


class MusicSmallTextSemibold(unittest.TestCase):
    """Owner, 16 Dec 5:47 PM: "Tap to add or remove" read grey though white: the thin Regular 17.
    Music's small text is Semibold 17; the Volume panel's ROOMS header 85% white."""
    SRC = (FW / "music.c").read_text()

    def test_semibold(self):
        self.assertNotIn("inter_regular_17", self.SRC)
        self.assertIn("glow_label(l, &inter_semibold_17, 0xFFFFFF, subtitle)", self.SRC)
        self.assertIn("lv_obj_set_style_text_opa(front, LV_OPA_COVER, 0);", self.SRC)   # glow text is full white (19 Dec)
        self.assertIn("U+00B7", (FW / "inter_semibold_17.c").read_text())   # "Spotify · Bedroom" has its dot


class SonosHasNoHomeButton(unittest.TestCase):
    """Owner 20 Dec 12:35 PM: the pull down is the way home, so the Home page left of Now playing (16 Dec) went.
    Music opens on Now playing, the first of four pages; leaving by a pull starts the snooze as the Home tap did."""
    SRC = (FW / "music.c").read_text()
    NAV = (FW / "nav.c").read_text()

    def test_no_home_page(self):
        self.assertNotIn("PG_HOME", self.SRC)
        self.assertNotIn("build_home", self.SRC)
        self.assertNotIn("nav_music_home", self.NAV)
        self.assertIn('{ "Now playing", "Controls", "Recent" }', self.SRC)
        self.assertIn("#define PAGES  3", (FW / "music_logic.c").read_text())         # the same count both sides
        self.assertIn("s_cur = PG_NOW;   // it always opens on Now playing", self.SRC)
        ph = self.NAV[self.NAV.index("static void music_pull_home(int phase, int dy, float v)"):]
        ph = ph[:ph.index("\n}\n")]
        self.assertLess(ph.index("music_left_by_hand();"), ph.index("panel_leave(466);"))
        lb = self.SRC[self.SRC.index("void music_left_by_hand(void)"):]
        self.assertIn("music_snooze_start(&s_snz, playing_now(), w);", lb[:lb.index("\n}\n")])


class ArtLinkFits(unittest.TestCase):
    """16 Dec 6:37 PM: Now playing blank on a Sonos Radio station. The request URL buffer (220)
    cut the encoded picture link and its "&s=176"; the bridge saw size 140 and half a link."""
    SRC = (FW / "music.c").read_text()

    def test_url_buffer_fits_the_longest_path(self):
        import re
        n = int(re.search(r"static char url\[(\d+)\];", self.SRC).group(1))
        path = int(re.search(r"static char path\[(\d+)\];   // worker task only; PSRAM", self.SRC).group(1))
        self.assertGreaterEqual(n, path + 100)                        # the bridge's address and the path
        self.assertIn("if (w >= (int)sizeof(url))", self.SRC)          # never sent cut off


class CoversSmallAndKept(unittest.TestCase):
    """Owner, 20 Dec 4:35 PM: "Music album art takes a long time to load". Three causes that day: a
    Sonos Radio link cut at 256 characters (refused 36 times), 62 KB of raw pixels a cover, and
    9 covers fetched 204 times."""
    SRC = (FW / "music.c").read_text()
    SD = (FW / "sonos_direct.c").read_text()

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        c, so = Path(cls.tmp.name) / "r.c", Path(cls.tmp.name) / "r.so"
        c.write_text('''#include "music_logic.h"
#include "sonos_parse.h"
static uint8_t buf[1000];
static music_ring_t r = { .buf = buf, .cap = 1000 };
void put(uint32_t k, int n, const uint8_t *d, int len) { music_ring_put(&r, k, n, d, len); }
int get(uint32_t k, int n, uint8_t *out) { int l = 0; const uint8_t *p = music_ring_get(&r, k, n, &l);
  if (!p) return 0; for (int i = 0; i < l; i++) out[i] = p[i]; return l; }
int link(const char *didl, char *out) { static char t[96], a[64], b[64], rel[SP_ART_URL];
  sp_didl(didl, t, 96, a, 64, b, 64, rel, sizeof(rel)); sp_art_url(out, SP_ART_URL, rel, "1.2.3.4"); return 1; }
''')
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(so), str(c),
                        str(FW / "music_logic.c"), str(FW / "sonos_parse.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.put.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_char_p, ctypes.c_int]
        cls.L.get.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_char_p]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def got(self, k, n):
        out = ctypes.create_string_buffer(1000)
        l = self.L.get(k, n, out)
        return out.raw[:l]

    def test_ring_never_gives_a_wrong_or_half_overwritten_cover(self):
        import random
        rnd, want = random.Random(1), {}
        for i in range(3000):
            k, n, d = rnd.randrange(12), rnd.choice((92, 176)), bytes([rnd.randrange(1, 256)]) * rnd.randrange(1, 400)
            self.L.put(k, n, d, len(d))
            want[(k, n)] = d
            self.assertEqual(self.got(k, n), d)            # the newest is always there
            for (a, b), v in want.items():
                self.assertIn(self.got(a, b), (v, b""))     # the rest: whole and right, or gone
        self.L.put(99, 92, b"x" * 501, 501)                # too big for the block: not kept
        self.assertEqual(self.got(99, 92), b"")

    def test_a_long_link_arrives_whole(self):
        url = "https://sonosradio.example.net/x?" + "&".join(f"k{i}=v%2F{i:04d}" for i in range(25))
        self.assertGreater(len(url), 300)
        out = ctypes.create_string_buffer(512)
        self.L.link(("<upnp:albumArtURI>" + url.replace("&", "&amp;") + "</upnp:albumArtURI>").encode(), out)
        self.assertEqual(out.value.decode(), url)
        self.assertIn("static char art[SP_ART_URL], rel[SP_ART_URL];", self.SD)
        for t in ("art[SP_ART_URL], state[10]", "static char s_have_art[SP_ART_URL];", "static char want[SP_ART_URL];",
                  ".buffer_size_tx = w > 400 ? 1536 : 0"):
            self.assertIn(t, self.SRC)

    def test_jpeg_asked_kept_and_raw_still_taken(self):
        f = self.SRC[self.SRC.index("static bool fetch_pic("):]
        f = f[:f.index("\n}\n")]
        self.assertLess(f.index("jpg_kept(key, n, &len)"), f.index("request(path"))   # kept: no request
        self.assertIn('s_jpg_off ? "" : "&f=jpg"', f)
        self.assertIn("if (got == bytes) { memcpy(px, in, bytes); ok = true; }", f)   # a bridge not restarted yet
        self.assertIn("if (ok) jpg_keep(key, n, in, got);", f)           # only one that decoded
        self.assertNotIn("s_jpg_buf[", self.SRC)   # no 96 KB held for good: Characters needs one big piece
        self.assertIn("    pc_only(0);\n    jpg_drop();\n", self.SRC)   # given back as Music closes (always, 27 Dec)
        self.assertIn("if (!s_jpg.buf && s_open", self.SRC)   # chat cards' covers load without it
        d = self.SRC[self.SRC.index("static bool jpg_decode("):]
        d = d[:d.index("\n}\n")]
        self.assertIn("int side = (n + 7) & ~7", d)
        self.assertIn("jpeg_dec_close(h);", d)

    def test_now_playing_before_recent_covers(self):
        w = self.SRC[self.SRC.index("static void worker(void *arg)"):]
        self.assertLess(w.index('fetch_pic(want, "140", ART_N, false)'), w.index('fetch_pic(want, "92", THUMB_N, false)'))


class FollowFingerKeepsSwipes(unittest.TestCase):
    """Owner, 17 Dec 4:37 PM: "follow finger should be a standard library for all relevant pages".
    Music's lists use ui_drag's ui_page_follow / ui_scroll_rubber, and sideways stays the page swipe
    and the sliders: Music decides first, and whatever a list moved meanwhile is put back."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.music_vol_gesture.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_bool, ctypes.c_bool, ctypes.c_int]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def g(self, dx, dy, vp, row, x0=200):
        return self.lib.music_vol_gesture(dx, dy, vp, row, x0)

    def test_sideways_is_the_page_or_the_slider(self):
        MG_VERTICAL, MG_VOLUME, MG_PAGE = 1, 2, 4
        for dx, dy in ((30, 5), (-30, 5), (20, 13), (-20, -13)):   # within 35°: the slider, as ui_drag decides
            self.assertEqual(self.g(dx, dy, False, True), MG_VOLUME, (dx, dy))
            self.assertEqual(self.g(dx, dy, True, True), MG_VOLUME, (dx, dy))
        for dx, dy in ((30, 5), (-30, 5), (20, 18), (-20, -18)):   # a page turns up to 45° (42° here)
            self.assertEqual(self.g(dx, dy, False, False), MG_PAGE, (dx, dy))
        self.assertEqual(self.g(5, 30, True, True), MG_VERTICAL)   # up/down in the Volume panel: the list's

    def test_a_claimed_drag_puts_the_lists_back(self):
        d = MUSIC[MUSIC.index("static void drag_tick("):]
        resets = [m.start() for m in re.finditer(r"lv_indev_reset\(in, NULL\);", d[:d.index("\n}\n")])]
        settles = [m.start() for m in re.finditer(r"list_settle\(\);", d)]
        self.assertEqual(len(resets), len(settles))   # every place Music takes the drag
        for r in resets:
            self.assertTrue(any(0 < r - st < 300 for st in settles), r)
        s = MUSIC[MUSIC.index("static void list_one_settle("):MUSIC.index("static void drag_tick(")]
        for n in ("lv_obj_set_style_translate_y(l, 0, 0);", "list_one_settle(s_spk_list);",
                  "list_one_settle(s_rec_list);", "list_one_settle(s_vp_list);"):
            self.assertIn(n, s)

    def test_lists_use_the_library(self):
        self.assertIn("ui_page_follow(s_vp_list);", MUSIC)
        self.assertIn("ui_scroll_rubber(l);", MUSIC)   # Speakers, Recent: the band, not the stretch
        self.assertNotIn("LV_OBJ_FLAG_SCROLL_ELASTIC", MUSIC)   # no Music-local elastic left


class RecentTapFeelsInstant(unittest.TestCase):
    """Owner, 19 Dec 7:55 AM: "Clicking a recent ... the delay is so long that it's hard to know if it
    worked" (the Mac asleep; it played straight to Sonos, slowly). Shown at the tap; the play goes
    first in the queue; the asleep Mac is skipped; the speaker gets time to add a streaming list."""
    SRC = (FW / "music.c").read_text()
    SD = (FW / "sonos_direct.c").read_text()

    def b(self, sig, src=None):
        x = (src or self.SRC)[(src or self.SRC).index(sig):]
        return x[:x.index("\n}\n")]

    def test_shown_in_the_same_tick(self):
        cb = self.b("static void rec_cb(lv_event_t *e)")
        for n in ("post_job(J_PLAY, NULL, s_rec_ids[i]);", "s_pend.on = i < s_d->nrec;", "now_fill();",
                  "pend_art(s_pend.art);", 'ESP_LOGI(TAG, "recent: tap->shown %d ms"'):
            self.assertIn(n, cb)
        self.assertLess(cb.index("post_job(J_PLAY"), cb.index("now_fill();"))   # the job's on its way first
        nf = self.b("static void now_fill(void)")
        self.assertIn('if (s_pend.on) {', nf)
        self.assertIn('snprintf(sub, sizeof(sub), "Starting…");', nf)

    def test_play_jumps_the_queue(self):
        self.assertIn("k == J_PLAY ? xQueueSendToFront(s_q, &j, 0) : xQueueSend(s_q, &j, 0)",
                      self.b("static bool post_job("))

    def test_failure_reverts_and_says_so(self):
        w = self.b("static void worker(void *arg)")
        play = w[w.index("case J_PLAY:"):w.index("case J_ROOM:")]
        self.assertIn('refused_line("Couldn\'t play that");', play)
        self.assertIn("s_play_res = -1;", play)
        self.assertEqual(play.count("s_play_res = 1;"), 2)   # speakers directly, or the Mac
        tick = self.b("void music_tick(void)")
        self.assertIn("if (s_pend.on && (s_play_res || now_ms() - s_pend.t0 > PEND_MAX_MS))", tick)
        self.assertIn("s_pend.on = false;", tick)
        self.assertIn('"recent: tap->%s %d ms"', tick)

    def test_asleep_mac_is_skipped(self):
        self.assertIn("#define MAC_DOWN_MS 30000", self.SRC)
        r = self.b("static int request_to(const char *path, esp_http_client_method_t m, char *out, int cap, int timeout, bool force)\n{")
        self.assertIn("if (!force && mac_down()) return -1;", r)
        self.assertIn("s_mac_down_until = now_ms() + MAC_DOWN_MS;", r)
        self.assertIn("answered = esp_http_client_fetch_headers(c) >= 0;", r)   # a 404 is still an answer
        self.assertIn("request_to(path, HTTP_METHOD_POST, buf, MBUF, 8000, true)", self.SRC)   # play's fallback: tried

    def test_mac_first_while_it_answers(self):
        """Owner, 20 Dec 12:20: still 30 s to a minute. The bridge played it in 2 s once asked; the
        keychain's own try on weak Wi-Fi ran ~16 s first. The Mac first while it's been answering;
        the speakers directly when it's away or couldn't; never played twice."""
        self.assertIn("#define MAC_FRESH_MS 60000", self.SRC)
        self.assertIn("static bool mac_fresh(void) { return s_mac_ok_at && !mac_down() && now_ms() - s_mac_ok_at < MAC_FRESH_MS; }", self.SRC)
        r = self.b("static int request_to(const char *path, esp_http_client_method_t m, char *out, int cap, int timeout, bool force)\n{")
        self.assertIn("s_mac_ok_at = now_ms();", r[r.index("} else {"):])   # only on an answer
        self.assertIn("if (answered) s_last_status = esp_http_client_get_status_code(c);", r)
        w = self.b("static void worker(void *arg)")
        play = w[w.index("case J_PLAY:"):w.index("case J_ROOM:")]
        mac1, direct, mac2 = play.index("if (mac_fresh())"), play.index("if (!played && !(mac_tried && s_last_status == 0) && sd_ready()"), play.index("if (!played && !mac_tried)")
        # a Mac try that got no answer at all may have started it: the speakers aren't asked on top (never twice)
        self.assertLess(mac1, direct)
        self.assertLess(direct, mac2)                       # the Mac after the speakers only if not asked yet
        self.assertIn("request_to(path, HTTP_METHOD_POST, buf, MBUF, 8000, false)", play[mac1:direct])   # skipped while down
        self.assertEqual(play.count("played = n > 0 || s_last_status == 200;"), 2)   # both Mac tries
        self.assertIn("played = n > 0 || s_last_status == 200;   // a 200 cut short still played", play)

    def test_quick_polls_after_a_tap(self):
        self.assertIn("#define FAST_POLL_EVERY 400", self.SRC)
        self.assertIn("next_state = now_ms() + (now_ms() < s_fast_until ? FAST_POLL_EVERY : 3000);", self.SRC)

    def test_stand_in_cover_never_cached(self):
        self.assertIn("music_scale565(s_thumb[k].px, THUMB_N, px, ART_N);", self.SRC)
        self.assertIn("if (key) pc_put(key, n, *px);", self.b("static void pic_keep("))

    def test_speaker_gets_time_to_add_a_list(self):
        self.assertIn("#define QUEUE_ADD_MS 10000", self.SD)
        self.assertIn('soap(c->ip, &AVT, "AddURIToQueue", s_args, QUEUE_ADD_MS)', self.SD)


class VolumeRingLogic(unittest.TestCase):
    """The volume ring around the glass, the room picker's lines and the side buttons' step (music_logic.c)."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ring.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c")], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        L.music_ring_hit.restype = ctypes.c_bool

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_sweep_and_hit(self):
        L = self.L
        self.assertEqual(L.music_ring_sweep(233 - 218, 233), 450)    # 9 o'clock: an eighth along (135 -> 180)
        self.assertEqual(L.music_ring_sweep(233, 233 - 218), 1350)   # 12 o'clock: halfway
        self.assertEqual(L.music_ring_sweep(233 + 218, 233), 2250)   # 3 o'clock
        self.assertTrue(L.music_ring_hit(233, 20))                   # top of the ring
        self.assertTrue(L.music_ring_hit(20, 233))
        self.assertFalse(L.music_ring_hit(233, 445))                 # the gap at the bottom: the page dots
        self.assertFalse(L.music_ring_hit(233, 158))                 # the cover
        self.assertFalse(L.music_ring_hit(147, 368))                 # previous
        self.assertFalse(L.music_ring_hit(319, 368))                 # next

    def test_a_still_hold_is_volume_moving_first_is_a_swipe(self):
        L = self.L
        MG_WAIT, MG_IGNORE, MG_RING = 0, 5, 6
        self.assertEqual(L.music_ring_hold(3, 2, 100), MG_WAIT)       # still, not long enough
        self.assertEqual(L.music_ring_hold(3, 2, 300), MG_RING)       # still for 300 ms: the hold
        self.assertEqual(L.music_ring_hold(12, 0, 100), MG_IGNORE)    # moved first: the pull down, a page
        self.assertEqual(L.music_ring_hold(12, 0, 900), MG_IGNORE)

    def test_travel(self):
        L = self.L
        self.assertEqual(L.music_ring_dsweep(3590, 10), 20)                 # the short way round
        self.assertEqual(L.music_ring_dsweep(10, 3590), -20)
        self.assertEqual(L.music_ring_move(50, 1350), 100)                  # half the ring: half the travel
        self.assertEqual(L.music_ring_move(50, 4000), 100)                  # stops at the limit
        self.assertEqual(L.music_ring_move(10, -2700), 0)
        x, y = ctypes.c_int(), ctypes.c_int()
        self.assertEqual(L.music_ring_point(50, ctypes.byref(x), ctypes.byref(y)), 270)   # half: the top
        self.assertEqual((x.value, y.value), (233, 15))
        self.assertEqual(L.music_ring_point(0, ctypes.byref(x), ctypes.byref(y)), 135)
        self.assertEqual(L.music_ring_point(100, ctypes.byref(x), ctypes.byref(y)), 45)

    def test_button_steps(self):
        b = self.L.music_btn_vol
        self.assertEqual([b(30, 1, 45), b(44, 1, 45), b(45, 1, 45), b(58, 1, 45)], [32, 45, 45, 58])   # above: left alone
        self.assertEqual([b(30, -1, 45), b(1, -1, 45), b(58, -1, 45)], [28, 0, 56])
        self.assertEqual(b(58, 1, 60), 60)                                   # a room of its own

    def test_picker_lines(self):
        m, s = ctypes.create_string_buffer(64), ctypes.create_string_buffer(48)
        self.L.music_pick_lines(b"Den", 6, True, 45, m, 64, s, 48)
        self.assertEqual((m.value.decode(), s.value.decode()), ("Den + 5", "Playing \u00b7 up to 45%"))
        self.L.music_pick_lines(b"Attic", 1, False, 60, m, 64, s, 48)
        self.assertEqual((m.value.decode(), s.value.decode()), ("Attic", "Idle \u00b7 up to 60%"))

    def test_sheet_lines(self):   # 27 Dec: the Speakers sheet's grey line for each room
        o = ctypes.create_string_buffer(64)
        for sel, w, line, want in ((True, b"", "Playing \u00b7 Apple Music".encode(), "Playing \u00b7 Apple Music"),
                                   (True, b"Den", b"Playing with Den", "In this group"),
                                   (False, b"Sonos Move", b"Playing with Sonos Move", "With Sonos Move"),
                                   (False, b"", b"Idle", "Idle"), (False, b"", b"", "Idle")):
            self.L.music_sheet_line(sel, w, line, o, 64)
            self.assertEqual(o.value.decode(), want)
