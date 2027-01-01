"""A drawing on its way, landing and opening full screen (22 Dec).

No glow: the status pill is enough.
The status pill is the only progress signal, run off draw_busy().

Once it's drawn it is decoded straight to full screen, which opens by itself in a call too, and its bubble goes in at the bottom of the chat under it as a dark
placeholder, the chat sent to it; words still coming in end their bubble and later words start a new one under it.
Full screen stays up till a tap or a swipe; closing it leaves Messages at the bubble where it landed (never moved:
22 Dec one moved after the call's rows was lost), and its picture is decoded again there. No room for full
screen: the bubble first, the reveal after the call. Nothing waits for a touch."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
read = lambda n: (FW / n).read_text()


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


TOUCH = ("lv_indev", "lv_event_get", "was_tap", "finger_down")   # anything that reads a finger


class NoGlow(unittest.TestCase):
    def test_gone(self):
        for f in ("ui_glow.c", "ui_glow.h", "ui_glow_logic.c", "ui_glow_logic.h"):
            self.assertFalse((FW / f).exists(), f)
        self.assertFalse((ROOT / "tests" / "host" / "test_drawing_glow.py").exists())
        for p in list(FW.glob("*.c")) + list(FW.glob("*.h")) + [FW / "CMakeLists.txt"]:
            t = p.read_text()
            for gone in ("ui_glow", "glow_strip", "GLOW_STRIPS", "glow_lut"):
                self.assertNotIn(gone, t, p.name)

    def test_pill_runs_off_draw_busy(self):
        d = read("draw.c")
        t = body(d, "void draw_tick(void)")
        self.assertIn("bool busy = draw_busy();", t)
        self.assertIn("ui_status_drawing(busy);", t)
        self.assertLess(t.index("ui_status_drawing(busy);"), t.index("for (int i = 0; i < DRAWS; i++)"))   # every tick, first
        self.assertEqual(d.count("ui_status_drawing("), 1)
        self.assertIn("return atomic_load(&s_drawing) || atomic_load(&s_job_draw) != 0 || atomic_load(&s_pending) != 0;",
                      body(d, "bool draw_busy(void)"))
        s = read("ui_status.c")
        self.assertIn('what == UI_BAR_UPDATING ? "Updating\\nUpdate" : "Drawing"', s)   # (28 Dec: "Updating" shares it)
        self.assertIn("s_dots_n = s_dots_n % 3 + 1;", body(s, "static void dots_tick(lv_timer_t *t)"))   # the three dots
        self.assertIn("void ui_status_drawing(bool on)", read("ui_status.h"))


class LandsInACallWhileWordsStream(unittest.TestCase):
    """Drawing done in a live call while Puffs' words are still streaming: the card is made, bound and the chat sent to
    it in the same draw_tick, with no input event anywhere on the way."""
    D = read("draw.c")
    N = read("nav.c")
    TICK = body(D, "void draw_tick(void)")

    def test_card_made_even_mid_words(self):
        c = body(self.N, "static bool card_make(")
        # the words' bubble ends first (shown whole), then the guard can't hold a drawing back
        # a drawing never waits (22 Dec): in a call the words' bubble ends first; the guard is for other cards only
        self.assertIn("if (drawing) drawing_turn_end();\n    else if (s_turn != TURN_NONE || (s_live && s_live_shown < s_live_len)) { bsp_display_unlock(); return false; }", c)
        seg = body(self.N, "static void drawing_turn_end(void)")
        for s in ("live_solid();", "reply_dots_end();", "s_turn = TURN_NONE;"):
            self.assertIn(s, seg)
        e = body(self.N, "static void reply_dots_end(void)")
        self.assertIn("s_live_shown = s_live_len; live_show();", e)   # the words so far, all of them
        self.assertIn("s_live = s_live_dots = NULL;", e)              # later words: a new bubble, under the card
        self.assertIn("lv_obj_t *row = chat_row(KIND_CARD);", c)      # appended: the last row

    def test_made_and_shown_in_one_tick(self):
        t = self.TICK
        made = t.index("if (!nav_chat_drawing(id, d.subject, when)) continue;")
        ph = t.index("nav_chat_drawing_placeholder(fid);")   # full screen first (every tick: test_drawing_once): the card in, dark, the same tick
        bound = t.index("bool took = had && nav_chat_drawing_bind(id, &m);")   # (no room for full screen: bubble first)
        self.assertLess(made, ph)
        self.assertLess(ph, bound)
        self.assertNotIn("return", t[:bound])   # nothing in between waits for a later tick
        self.assertIn("if (d.st == DC_PICTURE && !card_ready(d.seq)) continue;", t)
        self.assertIn("if (atomic_load(&s_bind) == seq || atomic_load(&s_full) == seq) return true;", body(self.D, "static bool card_ready(uint32_t seq)"))
        self.assertIn("b = in || !dd ? atomic_exchange(&s_bind, 0) : 0;", t)
        ph = body(self.N, "void nav_chat_drawing_placeholder(const char *id)")
        self.assertIn("camcard_show(k, true);", ph)   # unhidden, last, scrolled to
        self.assertLess(ph.index("s_camcards[k].reveal_wait = false;"), ph.index("camcard_show(k, true);"))   # never opened twice

    def test_bind_shows_and_scrolls(self):
        b = body(self.N, "bool nav_chat_drawing_bind(const char *id, media_pic_t *pic)")
        self.assertIn("camcard_take(k, pic);", b)
        take = body(self.N, "static void camcard_take(int k, media_pic_t *m)")
        self.assertIn("lv_image_set_src(s_camcards[k].part[i], &s_camcards[k].dsc[i]);", take)   # its parts get the picture
        self.assertTrue(take.rstrip().rstrip("}").rstrip().rstrip("}").rstrip().endswith("camcard_show(k, true);   // a drawing lands once its picture is whole"))
        self.assertIn("if (s_camcards[k].drawing) {", take[take.index("camcard_spin_sync(k);"):])
        show = body(self.N, "static void camcard_show(int k, bool land)")
        self.assertIn("if (lv_obj_has_flag(row, LV_OBJ_FLAG_HIDDEN)) lv_obj_remove_flag(row, LV_OBJ_FLAG_HIDDEN);", show)
        self.assertIn("if (land && !was) { camcard_to_bottom(k); scroll_newest(); }", show)
        # the scroll: laid out first, the last row put in view at once, then the glide; a call doesn't stop it
        sn = body(self.N, "static void scroll_newest_ms(int ms)")
        self.assertIn("chat_pads_bottom();", sn)
        self.assertIn("lv_obj_update_layout(s_chat_list);", body(self.N, "static void chat_pads_bottom(void)"))
        self.assertLess(sn.index("chat_show_row(lv_obj_get_child(s_chat_list, nc - 1));"), sn.index("if (!ms ||"))
        self.assertIn("(voicechat_moving() && !live_busy())", sn)   # in a call the glide goes on
        self.assertIn("if (s_live_call && !s_card_held) ui_glide_go_newest(s_chat_list, ms, LIVE_FLOAT_PX);", sn)   # (a tall card held at its top glides as one, 31 Dec)
        self.assertIn("else ui_glide_go(s_chat_list, ms);", sn)

    def test_no_touch_needed(self):
        for head in ("static bool card_make(", "bool nav_chat_drawing_bind(", "static void camcard_take(int k, media_pic_t *m)",
                     "static void camcard_show(int k, bool land)", "static void scroll_newest_ms(int ms)", "static void camcard_reveal(int k)"):
            seg = body(self.N, head)
            for t in TOUCH:
                self.assertNotIn(t, seg, head)
        for t in TOUCH:
            self.assertNotIn(t, self.TICK)

    def test_one_log_line(self):   # once a drawing (22 Dec: "-1 ms" on every later decode)
        lf = body(self.D, "static void landed(uint32_t seq, const char *how)")
        self.assertLess(lf.index("if (!atomic_compare_exchange_strong(&s_pending, &e, 0)) return;"), lf.index("use_log("))
        self.assertIn('use_log("drawing %u: in the chat %d ms after it was drawn%s, %s", (unsigned)seq, ms, how, nav_chat_scroll_why());', lf)
        self.assertIn("if (took) landed(b, \"\");", self.TICK)
        self.assertIn('landed(fu, " (full screen first)");', self.TICK)
        self.assertNotIn("now_ms() - s_pending_ms) : -1", self.D)
        sn = body(self.N, "static void scroll_newest_ms(int ms)")
        for why in ('"scrolled"', '"not scrolled (Messages not out: at the bottom when it opens)"', '"not scrolled (voice chat moving: at the bottom)"'):
            self.assertIn(why, sn)
        self.assertIn("const char *nav_chat_scroll_why(void);", read("nav.h"))


class RevealsByItself(unittest.TestCase):
    """Drawing done → full screen open with no input → a tap closes it → the bubble back with its picture, in place."""
    D = read("draw.c")
    N = read("nav.c")
    C = read("cam_alert.c")
    FULL = body(D, "static int full_show(uint32_t seq, bool reveal)")

    def test_full_screen_first(self):
        one = body(self.D, "static void draw_one(uint32_t seq)")
        rv = body(self.D, "static void reveal_now(uint32_t seq)")
        self.assertLess(rv.index("event(seq, DE_PICTURE, DRAW_OK);"), rv.index("s_first_r = full_show(seq, true);"))
        self.assertIn("if (s_first_r == -2) { reveal_now(seq); shown(seq, s_first_r); }", one)
        sh = body(self.D, "static void shown(uint32_t seq, int r)   //")
        self.assertLess(sh.index("if (r > 0) { atomic_store(&s_full, seq); bind_ahead(seq); return; }"), sh.index("show_card_picture(seq);"))   # the bubble's picture only if full screen couldn't open
        self.assertIn("if (r == 0) atomic_store(&s_nofull, seq);", sh)
        self.assertIn("cam_alert_reveal(id, subject, px, side);", self.FULL)
        self.assertIn('" in the call" : ""', self.FULL)
        # no bubble decode while it opens; none twice: a reveal asked for by nav goes later if there was no room
        self.assertIn("!cam_alert_waiting()", self.D[self.D.index("static int64_t looked;"):])
        r = body(self.D, "void draw_card_reveal(const char *id)")
        self.assertIn("if (atomic_compare_exchange_strong(&s_nofull, &e, 0)) { nav_chat_drawing_reveal_later(id); return; }", r)
        self.assertIn("static bool reveal_ok(void) { return !cam_alert_showing(); }", self.N)   # no live_busy / talk_busy

    def test_room_ladder(self):   # 11:50: "later (no room: PSRAM largest 216 KB)" while a tap then opened at 352 px
        f = self.FULL
        self.assertLess(f.index("nav_chat_drawing_drop_all();"), f.index("full_px(&side);"))
        self.assertLess(f.index("cam_alert_make_room(true);"), f.index("full_px(&side);"))
        lad = body(self.D, "static uint16_t *full_px(int *side)")
        self.assertIn("camplay_fits(free_now, largest, CAM_ALERT_PX, 1) ? CAM_ALERT_PX : CAM_STILL_PX", lad)   # 464, else 352
        self.assertIn("if (waited >= FULL_WAIT_MS) return NULL;", lad)
        self.assertIn("#define FULL_WAIT_MS 1000", self.D)
        nr = f[f.index("if (!px) {"):]
        nr = nr[:nr.index("return 0;")]
        self.assertIn("cam_alert_make_room(false);", nr)
        self.assertIn('use_log("drawing %u: later (no room for 352 px: PSRAM largest %u KB)"', nr)
        o = body(self.D, "static void open_one(uint32_t seq)")
        self.assertIn("if (r == 0 && reveal) {", o)   # a tap uses the same ladder
        later = body(self.N, "bool nav_chat_drawing_look(")
        self.assertIn("bool later_ok = reveal_ok() && (!s_reveal_later_noroom || (!live_busy() && !talk_busy()));", later)
        mr = body(self.C, "void cam_alert_make_room(bool on)")
        self.assertIn("player_mode(true);", mr)
        self.assertIn("if (!s_room_held) player_mode(false);", body(self.C, "static void free_all(void)"))
        sh = body(self.C, "static void show(const char *id, const char *where, const char *line, uint16_t *px, int side, bool over_app, bool opened, bool still)")
        self.assertLess(sh.index("free_all();"), sh.index("s_room_held = false;"))   # the player owns it now
        self.assertIn("now_ms() - s_room_at > ROOM_HOLD_MS) { s_room_held = false; player_mode(false); }", body(self.C, "void cam_alert_tick(void)"))

    def test_stays_up_through_the_call(self):
        tick = body(self.C, "void cam_alert_tick(void)")
        self.assertIn("else if (!app_screen_awake() || (talking && !s_still_only)) leave(false);", tick)
        self.assertNotIn("s_reveal_now", self.C)   # no timeout
        self.assertNotIn("DRAW_REVEAL_MS", read("draw_logic.h"))
        self.assertIn("if (s_still_only) {   // a drawing", body(self.C, "bool cam_alert_tell(void)"))   # a talk press still closes it
        self.assertIn("cam_alert_showing()", body(read("voicechat.c"), "static void pal_live_watch(int64_t now)"))
        for gone in ("live_stop", "live_hang", "audio_stop", "i2s_"):
            self.assertNotIn(gone, self.C)

    def test_placeholder_is_dark(self):
        ph = body(self.N, "void nav_chat_drawing_placeholder(const char *id)")
        self.assertIn("if (!camcard_px(k)) camcard_bare(k);", ph)   # its small picture; dark only without one (30 Dec: test_drawing_never_black)
        self.assertIn("lv_obj_add_flag(s_camcards[k].ptail, LV_OBJ_FLAG_HIDDEN);", ph)
        self.assertNotIn("camcard_fail_look", ph)
        self.assertIn("lv_obj_t *clip = box(c, CAMCARD_W, CAMCARD_H, s_bubble_r, CAMCARD_DARK);", self.N)
        drop = body(self.N, "static void camcard_drop_px(int k)")
        self.assertIn("if (s_camcards[k].drawing && !s_camcards[k].noroom) lv_obj_add_flag(s_camcards[k].ptail, LV_OBJ_FLAG_HIDDEN);", drop)
        self.assertIn("lv_image_set_src(s_camcards[k].part[i], NULL);", drop)   # no picture parts while waiting
        # white only as a failure or "Tap to show the drawing"
        fl = body(self.N, "static void camcard_fail_look(int k, bool fail, const char *words)")
        self.assertIn("if (s_camcards[k].ptail && !camcard_px(k)) lv_obj_add_flag(s_camcards[k].ptail, LV_OBJ_FLAG_HIDDEN);", fl)
        self.assertEqual(self.N.count("camcard_fail_look(k, true,"), 1)   # "Tap to show the drawing" (noroom)
        self.assertIn("camcard_fail_look(k, failed && words && *words, words);", self.N)   # a failure's words

    def test_a_tap_closes_it_to_the_bubble_in_place(self):
        self.assertIn("leave(false);", body(self.C, "static void tap_cb(lv_event_t *e)"))
        self.assertIn("free_all();", body(self.C, "static void leave(bool slide_away)"))
        self.assertIn("free_all();", body(self.C, "static void push_gone(void *o)"))   # a swipe up
        fa = body(self.C, "static void free_all(void)")
        ask = "const bool revealed = s_reveal && s_by_hand && s_root;"
        self.assertLess(fa.index(ask), fa.index("s_root = s_img"))   # asked while it is there (31 Dec: after it, never true)
        for hand in ("static void tap_cb(lv_event_t *e)", "static void gesture_cb(lv_event_t *e)", "static void push_end(bool gone, float v)"):
            self.assertIn("s_by_hand = ", body(self.C, hand))
        self.assertEqual(self.C.count("s_by_hand = "), 4)   # those three and the end of it
        self.assertTrue(fa.rstrip().rstrip("}").rstrip().endswith("if (revealed) nav_chat_drawing_closed(s_id);   // a drawing's reveal closed: Messages at it, the newest (22 Dec)"))
        cl = body(self.N, "void nav_chat_drawing_closed(const char *id)")
        self.assertIn("const bool stay = s_panel || s_v[SHEET_CHAT] < 1.0f || live_busy() || talk_busy() || nav_sheets_moving();", cl)
        self.assertIn("if (!stay && k >= 0", cl)   # an app, home, a talk, a move: left as they are
        self.assertNotIn("nav_chat_open_over", cl)
        self.assertIn("chat_show_row(lv_obj_get_parent(lv_obj_get_parent(s_camcards[k].clip)));", cl)   # in view where it is
        for gone in ("camcard_to_bottom", "move_to_index", "reply_dots_end", "s_turn = ", "lv_obj_set_pos", "lv_obj_set_parent"):
            self.assertNotIn(gone, cl)   # never moved, never placed outside the list
        self.assertIn("panel_close_now();", body(self.N, "void nav_chat_open_over(void)"))
        self.assertIn("pl_leave(&s_pl);", body(self.N, "static void panel_close_now(void)"))
        # its picture back: the look asks for it once it's on the glass and the player is gone, and binds it in place
        look = body(self.N, "bool nav_chat_drawing_look(")
        self.assertIn("else if ((!px || s_camcards[k].soft) && still && want && !want[0]) strlcpy(want, s_camcards[k].id, n);", look)
        self.assertIn("if (w != nr) atomic_store(&s_job_show, w);", self.D)
        show = body(self.N, "static void camcard_show(int k, bool land)")
        self.assertIn("if (land && !was) {", show)   # a later bind: already shown, so it stays put

    def test_a_tap_open_cancels_a_later_reveal(self):
        tap = body(self.N, "static void camcard_tap_cb(lv_event_t *e)")
        self.assertLess(tap.index("s_reveal_later[0] = 0;"), tap.index("draw_card_tap(s_camcards[k].id);"))


if __name__ == "__main__":
    unittest.main()
