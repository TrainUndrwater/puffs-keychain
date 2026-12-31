"""Round 3 from the test sheet (owner, 11 Dec 9:31-9:39): the drawer's text clears the
next row; alert cards with icons, a red bin under a drag, the rest sliding up, a squeeze
on tap; a blurred pal behind the stack; a long alert opens at its first line; Ask carries
the alert; every screen goes home after a minute untouched."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NAV = (ROOT / "firmware/main/nav.c").read_text()
WATCH = (ROOT / "firmware/main/watch.c").read_text()
TALK = (ROOT / "firmware/main/talk.c").read_text()
MAIN = (ROOT / "firmware/main/main.c").read_text()
AVATAR = (ROOT / "firmware/main/avatar.c").read_text()
FONT28 = (ROOT / "firmware/main/inter_regular_28.c").read_text()


def body(src, start, end="\n}\n"):
    i = src.index(start)
    return src[i:src.index(end, i + len(start))]


UICARD = (ROOT / "firmware/main/ui_card.c").read_text()


class DrawerGap(unittest.TestCase):
    """6:29: 8 px of black between an icon and its name, 28 px from the name to the next row.
    Measured on the keychain's screenshot at 10:39 with the name's box 14 px under the
    icon: icon ends 296, letters 319-339, next row's icon starts 354 (22 px above the
    name, 14 below). Moving the box up 14 px gives 8 and 28."""
    def test_gaps(self):
        # last night's drawer (owner, 21 Dec 2:14 PM): 100 px icons, the name's box right at the icon's bottom, rows 166
        # apart (where they really land, measured by LVGL: test_drawer_layout.py)
        self.assertIn("lv_obj_align(l, LV_ALIGN_TOP_MID, 0, UNIT_ICON_Y + APP_ICON + APP_LABEL_DY - lv_obj_get_height(l) / 2);", NAV)   # in its unit
        self.assertIn("#define APP_LABEL_DY   18 ", NAV)
        self.assertIn("#define APPS_ROW(r)  (APPS_ICON_TOP + APP_ICON / 2 - APPS_GRID_Y + (r) * 166)", NAV)
        self.assertIn("LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_EVENT_BUBBLE", NAV)   # the drawer scrolls


class Cards(unittest.TestCase):
    def test_mockup_values(self):   # 10:26 mockup, then the card library (owner approved, 13 Dec)
        self.assertRegex(WATCH, r"#define CARD_W\s+386")
        self.assertIn("#define CARD_GAP UI_CARD_GAP", WATCH)
        cols = body(WATCH, "static uint32_t alert_colour(")
        for t, c in (("invite", "0xFF6B5E"), ("reply", "0x4DA3FF"), ("todo", "0x4CD97B"), ("watch", "0xC08CFF")):
            self.assertIn(c, cols)
        self.assertIn("return 0xFFB340;", cols)   # a question
        card = (body(WATCH, "static lv_obj_t *alert_slot(") + body(WATCH, "static void alert_card_in("))
        # Apple Watch style (owner, 18 Dec 7:37 PM "Ship it", watch-alerts.png): the kind's icon white
        # on a tile in its colour over the card's corner, the age top right, title bold, words under
        for v in ("box(slot, CARD_W, LV_SIZE_CONTENT, UI_CARD_RADIUS + 2, AW_FILL)",
                  "alert_icon_in(tile, w->type, w->source, 0xFFFFFF)",
                  "box(c, AW_TILE, AW_TILE, AW_TILE_R, alert_colour(w->type));",
                  "alert_age(w->age, w->at, age_s, sizeof(age_s))",
                  "aw_text(c, &inter_semibold_24, 0xFFFFFF, title, tw, AW_TITLE_MAX)",
                  "aw_text(c, &inter_regular_23, AW_BODY_COL, w->question, tw, AW_BODY_MAX)",
                  "aw_text(c, &inter_semibold_24, 0xFFFFFF, w->question, tw, AW_TITLE_MAX + 1)"):
            self.assertIn(v, card)
        self.assertNotIn("static const char *alert_source(", WATCH)   # no source line: the tile says it

    def test_red_pill_never_past_the_card(self):
        # its own rounded pill in the gap, 8 px short of the card: no red corner past the card's curve
        card = (body(WATCH, "static lv_obj_t *alert_slot(") + body(WATCH, "static void alert_card_in("))
        self.assertIn("box(slot, 0, 0, UI_CARD_RADIUS, COL_DEL)", card)
        self.assertIn("lv_obj_add_flag(slot, LV_OBJ_FLAG_OVERFLOW_VISIBLE);", card)   # the card isn't cut at the slot's edge
        # 10:35 screenshot: LV_PCT(100) of a content-sized slot is 0 px, so no red showed
        self.assertNotIn("LV_PCT(100)", card)
        self.assertIn("lv_obj_set_size(rv, w, lv_obj_get_height(slot));", body(WATCH, "static void reveal_set("))
        self.assertIn("#define RV_GAP 8", WATCH)
        rw = lambda dx: max(0, abs(dx) - 8)   # reveal_w, as written
        self.assertIn("int w = LV_ABS(dx) - RV_GAP; return w < 0 ? 0 : w;", WATCH)
        for dx in (0, 5, 8, -8):
            self.assertEqual(rw(dx), 0)
        self.assertEqual(rw(100), 92)
        self.assertEqual(rw(-100), 92)
        self.assertIn("reveal_set(slot_of(o), v);", body(WATCH, "static void card_x("))
        self.assertIn("slot_red(slot_of(a->var), false);", body(WATCH, "static void card_back("))

    def test_bin_on_the_uncovered_side(self):
        self.assertIn("static bool reveal_bin_left(int dx) { return dx > 0; }", WATCH)
        rs = body(WATCH, "static void reveal_set(")
        self.assertIn("lv_obj_align(rv, reveal_bin_left(dx) ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, 0, 0);", rs)
        self.assertIn("lv_obj_align(bin, reveal_bin_left(dx) ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID", rs)
        self.assertEqual((body(WATCH, "static lv_obj_t *alert_slot(") + body(WATCH, "static void alert_card_in(")).count("LV_SYMBOL_TRASH"), 1)   # one bin, not two

    def test_cards_below_slide_up(self):
        gone = body(WATCH, "static void card_gone(")
        self.assertIn('post_job(J_ACT, s_clear_id, "no");', gone)
        self.assertNotIn("bg_opa(slot", gone)
        self.assertLess(gone.index("ui_rows_mark(list);"), gone.index("lv_obj_add_flag(slot, LV_OBJ_FLAG_HIDDEN);"))
        self.assertIn("ui_rows_go(list, slot,", gone)   # (run in LVGL: test_ui_motion.py)
        self.assertIn("lv_obj_delete_async(slot);", body(WATCH, "static void slot_gone("))

    def test_squeeze_then_open(self):   # 13 Dec: through ui_press, never a scaled layer
        sq = body(WATCH, "static void card_squeeze(", "\n")
        self.assertIn("ui_press_squeeze(c, in);", sq)
        self.assertNotIn("transform_scale", body(WATCH, "static void card_cb(", "\nstatic void card_free_cb"))
        cb = body(WATCH, "static void card_cb(")
        self.assertIn("card_squeeze(c, true);", cb)

    def test_pal_gradient_behind_the_stack(self):
        # 13 Dec (owner: the gradient library on several surfaces): the pal's colours as opaque
        # bands, not the 434 KB blurred picture read under every frame
        bd = body(WATCH, "static void stack_backdrop(bool on)")
        # 22 Dec: one purple for every pal, Messages' own bands (27 Dec: held while shown, nav frees them)
        self.assertIn("if (on && nav_chat_bands_take()) {", bd)
        self.assertNotIn("avatar_pal_colours", bd)
        self.assertIn("stack_backdrop_off();", bd)
        self.assertNotIn("ui_backdrop_free", body(WATCH, "static void stack_backdrop_off(void)   //"))
        self.assertNotIn("avatar_pal_blur", WATCH)
        lo = body(WATCH, "static void list_open(int page)\n{")
        self.assertLess(lo.index("stack_backdrop(page != P_NOW);"), lo.index("avatar_cover(true);"))
        self.assertIn("stack_backdrop_off();", body(WATCH, "static void close_all(void)\n{"))
        keep = lambda v, k: (v * 256 * 256 * k) >> 24   # the scale step, as written, for a flat colour v
        self.assertEqual(keep(255, 128), 127)
        self.assertEqual(keep(200, 166), 129)

    def test_quiet_switch(self):   # 10:31: nothing aloud overnight
        q = body(NAV, '    if (!strcmp(what, "quiet") || !strcmp(what, "loud")) {', "\n    }\n")
        self.assertIn('audio_set_incognito(!strcmp(what, "quiet"));', q)

    def test_alert_text_on_the_card_library(self):   # sheet #38 (+2 px) superseded by ui_card, 13 Dec
        for f in ("inter_semibold_24", "inter_regular_23", "inter_regular_21"):
            self.assertIn(f"LV_FONT_DECLARE({f});", UICARD)
        cm = (ROOT / "firmware/main/CMakeLists.txt").read_text()
        self.assertIn('"inter_regular_23.c" "inter_regular_21.c"', cm)
        self.assertIn('"ui_card.c" "ui_card_fmt.c"', cm)

    def test_test_alerts_are_tagged(self):   # 6:32: tell tests from real alerts
        self.assertIn('static bool is_test_alert(const char *id) { return !strncmp(id, "test-", 5); }', WATCH)
        card = (body(WATCH, "static lv_obj_t *alert_slot(") + body(WATCH, "static void alert_card_in("))
        self.assertIn('is_test_alert(w->id) ? " \\xc2\\xb7 TEST" : ""', card)   # beside the age now
        self.assertIn('is_test_alert(s_d.items[i].id) ? "TEST: " : ""', body(WATCH, "static void post_alerts("))
        seed = (ROOT / "tools/seed_test_watches.py").read_text()
        self.assertIn('"id": f"test-a{n}"', seed)   # the seed's ids are what the tag keys on

    def test_brightness_like_volume(self):   # 6:30: bigger touch area, a live percentage
        self.assertIn("lv_obj_set_ext_click_area(pl->track, 20);", body(NAV, "static void m_slider("))
        self.assertIn('if (s_bright_val) lv_label_set_text_fmt(s_bright_val, "%d%%", pct);', body(NAV, "static void bright_same(int pct)     //"))
        self.assertIn("s_bright_val = m_value(r, bt, false);", NAV)

    def test_arc_shadow_under_the_equalizer(self):   # 6:33: the shadow stayed; gone 17 Dec (#10, no background)
        spr = (ROOT / "firmware/main/sprites.c").read_text()
        render = body(spr, "void sprites_voice_render(", "\n}\n")
        self.assertNotIn("shadow", render.split("{", 1)[1])
        self.assertIn("memset(alpha, 0, (size_t)w * h);", render)

    def test_alerts_reach_chat_only_when_tapped(self):   # 6:34: staged until you pick one
        post = body(WATCH, "static void post_alerts(", "\n}\n")
        self.assertIn("if (!*s_open_alert || !nav_chat_settled() || talk_busy()) return;", post)
        self.assertEqual(WATCH.count("nav_chat_alert3("), 1)          # only post_alerts puts an alert in chat
        self.assertEqual(WATCH.count('post_job(J_SAY, id, "q&chat=1")'), 1)   # and only it reads one out
        self.assertEqual(WATCH.count("strlcpy(s_open_alert, id"), 1)   # set by open_alert alone
        # open_alert runs after a tap on a card (s_open_after), never on arrival
        self.assertIn("open_alert_messages(id); }", body(WATCH, "static void card_open_timer("))

    def test_pal_bottom_edge_clean(self):   # 6:28: bright lines under the fox and the monster
        spr = (ROOT / "firmware/main/sprites.c").read_text()
        bc = body(spr, "static void bottom_clean(", "\n}\n")
        self.assertIn("#define BOTTOM_FADE 16", spr)
        self.assertIn("if (b - a + 1 <= 4 && a >= 3 && !LIT(a - 1) && !LIT(a - 2))", bc)   # an island under a gap goes
        self.assertIn("span[2 * y] = span[2 * y + 1] = 0;", bc)                         # and its rows are free again
        self.assertIn("if (ok) bottom_clean(slot, s_w, s_h);", spr)                    # every packed frame

    def test_fps_hook(self):
        self.assertIn('if (!strcmp(what, "alertdrag")) { nav_home(); watch_drag_test(); return true; }', NAV)
        self.assertIn("alertdrag: %d frames in 4 s", WATCH)


class Messages(unittest.TestCase):
    def test_long_alert_opens_at_its_first_line(self):
        a = body(NAV, "bool nav_chat_alert3(", "\nbool nav_chat_take_tap")
        self.assertIn("top = lv_obj_get_child(s_chat_list, -1);", a)
        self.assertIn("s_alert_top = top;", a)
        self.assertLess(a.index("scroll_newest();"), a.index("if (s_alert_top) {"))

    def test_ask_carries_the_alert(self):
        tap = body(MAIN, "case EV_CHAT_TAP:", "talk_start_text(word, tid)")
        self.assertLess(tap.index("talk_ask_about(tid);"), tap.index("app_post(EV_PTT_START, 3);"))
        self.assertIn('if (*s_ask_alert) esp_http_client_set_header(c, "X-Puffs-Alert", s_ask_alert);', TALK)
        self.assertIn("done:\n    s_ask_alert[0] = 0;", TALK)   # only that one question


class IdleHome(unittest.TestCase):
    def should_close(self, idle, open_, busy, dragging):   # screens_should_close, as written
        return open_ and not busy and not dragging and idle > 60000

    def test_rule(self):
        self.assertIn("return open && !busy && !dragging && idle_ms > CHAT_IDLE_MS;", NAV)
        self.assertIn("#define CHAT_IDLE_MS 60000", NAV)   # one minute, shared with the chat
        self.assertTrue(self.should_close(60001, True, False, False))
        self.assertFalse(self.should_close(59000, True, False, False))
        self.assertFalse(self.should_close(90000, False, False, False))
        self.assertFalse(self.should_close(90000, True, False, True))

    def test_every_screen(self):
        opn = body(NAV, "static bool screens_open(void)", "\n")
        for s in ("s_panel", "s_v[SHEET_TRAY] > 0", "watch_active()"):   # Settings/Pals/apps, drawer, Watching/Alerts
            self.assertIn(s, opn)
        tick = body(NAV, "static void screens_idle_tick(void)")
        self.assertIn("watch_idle_close(\"idle minute\");", tick)   # the Watching app; Alerts stays (20 Dec)
        self.assertIn("go(s_home, LV_SCR_LOAD_ANIM_NONE);", tick)
        self.assertIn("settle(SHEET_TRAY, false);", tick)
        self.assertIn("lv_display_get_inactive_time(NULL)", tick)   # any touch resets it
        self.assertIn("screens_idle_tick();", body(NAV, "void nav_tick(void)"))

    def test_never_while_busy(self):
        b = body(NAV, "static bool screens_busy(void)")
        for s in ("talk_busy()", "s_turn != TURN_NONE", "s_handsfree", "audio_note_active()",
                  "audio_chime_played_at()", "s_voice_busy_kind[k]", "s_chime_busy_kind[k]"):
            self.assertIn(s, b)
        self.assertIn("if (!open || screens_busy()) s_screens_busy_at = now;", NAV)

    def test_watching_swipes_itself_away(self):
        c = body(WATCH, "void watch_idle_close(const char *why)")
        self.assertIn("gp_spring(&s_sw_y, sw_apply, sw_done_close, 0, s_list_page == P_NOW ? -466 : 466, 0, 0.40f, 0.90f);", c)


if __name__ == "__main__":
    unittest.main()


class PalsFreedOnClose(unittest.TestCase):
    """The Pals picker is a panel, not a screen: its pictures are freed in panel_closed
    (11 Dec: the SCREEN_UNLOADED hook never fired, so the 6:27-6:44 freezes' memory stayed)."""
    def test_freed_when_the_panel_closes(self):
        src = (ROOT / "firmware/main/nav.c").read_text()
        self.assertIn("if (a->var == s_pals) pals_closed();", src)
        self.assertNotIn("LV_EVENT_SCREEN_UNLOADED", src)
        self.assertRegex(src, r"static bool pal_wanted\(int i\)[\s\S]{0,300}s_pals_open && d <= 1")

    def test_lvgl_traps_instead_of_spinning(self):
        self.assertIn('CONFIG_LV_ASSERT_HANDLER_INCLUDE="../../../../main/lv_assert_trap.h"',
                      (ROOT / "firmware/sdkconfig.defaults").read_text())
        self.assertIn("__builtin_trap()", (ROOT / "firmware/main/lv_assert_trap.h").read_text())


class PalsBorrowStills(unittest.TestCase):
    """The picker borrows the quick-ask stills' PSRAM while open, so all three of its
    pictures fit (11 Dec 7:05: grey circles after 50 rounds)."""
    def test_lent_on_open_returned_after_freeing(self):
        nav = (ROOT / "firmware/main/nav.c").read_text()
        self.assertRegex(nav, r"s_pals_open = true;\s*sprites_lend_stills\(true\);")
        self.assertRegex(nav, r"pal_free\(i\);\s*pal_res_give\(\);[^\n]*\n\s*sprites_lend_stills\(false\);")   # (27 Dec: the kept preview block between)

    def test_sprites_free_and_reload(self):
        sp = (ROOT / "firmware/main/sprites.c").read_text()
        self.assertIn("if (s_lend || s_rel_req || !strcmp(s_talk_still_dir, s_dir)) return;", sp)
        self.assertRegex(sp, r"if \(s_lend && \(s_talk_still\[0\] \|\| s_talk_still\[1\]\)\)[\s\S]{0,200}s_talk_still_dir\[0\] = 0;")


class PalsSwipeOverWifi(unittest.TestCase):
    """palnext/palprev/palpick drive the picker for the swipe test (owner, 11 Dec 7:15)."""
    def test_commands(self):
        nav = (ROOT / "firmware/main/nav.c").read_text()
        i = nav.index('if (!strncmp(what, "pal", 3) && strcmp(what, "pals"))')
        self.assertLess(i, nav.index("panel_close_now();\n    stop_settle(SHEET_CHAT);"))   # 7:40: it closed the picker first
        self.assertIn('else if (ok && !strcmp(what, "palpick")) pals_choose_cb(NULL);', nav)


class SharedPress(unittest.TestCase):
    """One press feel, in ui_press.c, for every screen (owner, 11 Dec 7:43)."""
    def test_no_copies_left(self):
        nav = (ROOT / "firmware/main/nav.c").read_text()
        watch = (ROOT / "firmware/main/watch.c").read_text()
        for src in (nav, watch):
            self.assertNotIn("static void press_cb(", src)
            self.assertNotIn("static void squish_cb(", src)
            self.assertNotIn("static void bounce_click(", src)
        self.assertGreaterEqual(nav.count("ui_press_add("), 2)   # the Pals Choose button went (tap-to-pick, 13 Dec)
        self.assertIn("ui_press_add_then(b, cb, ud);", watch)
        press = (ROOT / "firmware/main/ui_press.c").read_text()
        self.assertIn("#define PRESS_IN   220", press)   # 86%, as the buttons had
        self.assertIn("lv_anim_path_overshoot", press)
        self.assertIn("#define THEN_MS    220", press)   # the alert actions wait for the pop, as before
        self.assertIn('"ui_press.c"', (ROOT / "firmware/main/CMakeLists.txt").read_text())


class SharedDrag(unittest.TestCase):
    """One drag feel, ui_drag.c: 1:1 follow, a flick projected, past half a page it goes
    (owner, 11 Dec 7:43). Alert cards now clear on a fast fling too."""
    def test_cards_and_pals_use_it(self):
        watch = (ROOT / "firmware/main/watch.c").read_text()
        nav = (ROOT / "firmware/main/nav.c").read_text()
        self.assertIn("int go = ui_drag_release(&s_cd.g, p.x, CARD_W, 12);", watch)
        self.assertNotIn("card_should_clear", watch)
        self.assertIn("s_pal_go = -ui_drag_release(&g, p.x, PAL_PAGE, PAL_TAP);", nav)   # PAL_TAP 24 (pals_logic.h)
        drag = (ROOT / "firmware/main/ui_drag.c").read_text()
        self.assertIn("return rest > page / 2 ? 1 : rest < -page / 2 ? -1 : 0;", drag)
        self.assertIn("if (g->d < min_px && g->d > -min_px) return 0;", drag)


class EverySurfaceShared(unittest.TestCase):
    """Every surface uses ui_press / ui_drag (owner, Sonos thread 7:59): no screen keeps
    its own finger tracker, projection or squish."""
    def test_no_screen_tracks_the_finger_itself(self):
        for f in ("nav.c", "watch.c", "music.c"):
            src = (ROOT / "firmware/main" / f).read_text()
            for own in ("gp_track(", "gp_track_reset(", "gp_velocity(", "gp_project(", "static void press_cb("):
                self.assertNotIn(own, src, f"{f}: {own}")

    def test_press_keeps_drawn_size_for_buttons(self):
        press = (ROOT / "firmware/main/ui_press.c").read_text()
        self.assertIn("lv_obj_check_type(o, &lv_image_class)", press)   # icons scale
        self.assertIn("lv_obj_set_style_transform_width(o, w * (v - 256) / 512, 0);", press)   # buttons: no tearing


class EdgeSwipeOption(unittest.TestCase):
    """ui_drag can say a swipe started at an edge (Music's rule, 8:37); no other screen uses it yet."""
    def test_option_exists_and_is_opt_in(self):
        drag = (ROOT / "firmware/main/ui_drag.c").read_text()
        self.assertIn("if (start_y < edge_px) return -1;", drag)
        self.assertIn("if (start_y >= screen_h - edge_px) return 1;", drag)
        for f in ("nav.c", "watch.c"):
            self.assertNotIn("ui_drag_edge(", (ROOT / "firmware/main" / f).read_text(), f)


class DeviceTestsShareOneGestureHelper(unittest.TestCase):
    """Device tests drive gestures through Device.swipe only (owner, 7:59)."""
    def test_no_raw_swipe_commands(self):
        runs = (ROOT / "tests/device/run_tests.py").read_text()
        self.assertNotIn('cmd("swipe', runs)
        self.assertIn("def swipe(self, direction: str)", (ROOT / "tests/device/puffs_device.py").read_text())


class FrameMeterAndMemAudit(unittest.TestCase):
    """One swipe frame meter for every screen, and PSRAM marks (owner, 11 Dec 9:38)."""
    def test_fpsswipe_feeds_the_real_touch_path_and_times_frames(self):
        fps = (ROOT / "firmware/main/ui_fps.c").read_text()
        self.assertIn("lv_indev_set_read_cb(s_in, read_cb);", fps)
        self.assertIn("LV_EVENT_RENDER_READY", fps)
        self.assertIn("over 50 ms", fps)
        self.assertIn('"fpsswipe "', (ROOT / "firmware/main/nav.c").read_text())

    def test_start_up_and_panels_mark_psram(self):
        main = (ROOT / "firmware/main/main.c").read_text()
        for step in ("screen and draw buffers", "card and audio", "pal (avatar)", "music", "wake word"):
            self.assertIn(f'mem_mark("{step}");', main)
        self.assertIn('"Music open"', (ROOT / "firmware/main/nav.c").read_text())


class FadeFreedWhenCovered(unittest.TestCase):
    """11 Dec 1:24: Music re-opened ~184 KB short. The pal's fade snapshot (s_w*s_h*2) was taken
    as the panel closed, then the pal was covered again and the snapshot stayed allocated."""
    def test_cover_frees_the_fade(self):
        src = (Path(__file__).resolve().parents[2] / "firmware/main/sprites.c").read_text()
        b = src[src.index("if ((s_paused || held()) && !listen_anim && !g_own_back && !s_rebuilt_show && !s_face_new && !face_pending) {"):]
        b = b[:b.index("s_still_shown = SPR_COUNT;")]
        self.assertIn("bigbuf_drop(fade_from);", b)   # freed now, not pooled
        self.assertIn("fade_from = NULL;", b)
        self.assertIn("fade_left = 0;", b)
        self.assertLess(b.index("bigbuf_drop(fade_from);"), b.index("continue;"))


class BarShadows(unittest.TestCase):
    """Test sheet #42: one soft shadow behind the whole equalizer arc (owner, 13 Dec: not one per
    bar). Made once as a blurred mask; voice_draw draws only the band and white bars."""
    # 17 Dec (#10, "without the background"): the arc's shadow and band are gone; the bars stand
    # alone in purple on black (tests/host/test_listening_arc.py, test_micro_anim.py)
    def test_no_per_bar_shadow(self):
        src = (ROOT / "firmware/main/sprites.c").read_text()
        d = src[src.index("static void voice_draw("):]
        d = d[:d.index("\n}\n")]
        self.assertNotIn("pass", d)
        self.assertNotIn("V_BAR_SH", src)
        self.assertIn("vbar(t, cx, cy, ca, sa, r0, r1, hw, purple);", d)

    def test_no_arc_shadow_any_more(self):
        src = (ROOT / "firmware/main/sprites.c").read_text()
        for gone in ("shadow_make(", "box_pass(", "V_SH_", "s_sh"):
            self.assertNotIn(gone, src)
