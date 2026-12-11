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
FONT28 = (ROOT / "firmware/main/inter_regular_28.c").read_text()


def body(src, start, end="\n}\n"):
    i = src.index(start)
    return src[i:src.index(end, i + len(start))]


class DrawerGap(unittest.TestCase):
    def test_text_clears_the_next_row_by_10(self):
        off = int(re.search(r"at\(l, cx, cy \+ 50 \+ (\d+) \+ 18\);", NAV).group(1)) + 50 + 18
        pitch = int(re.search(r"#define APPS_ROW\(r\)\s+\(271 - APPS_GRID_Y \+ \(r\) \* (\d+)\)", NAV).group(1))
        lh = int(re.search(r"\.line_height = (\d+)", FONT28).group(1))
        label_bottom = off + lh // 2            # at() centres the label
        next_icon_top = pitch - 50              # 100 px icons
        self.assertGreaterEqual(next_icon_top - label_bottom, 10)
        self.assertGreaterEqual(off - lh // 2 - 50, 0)   # still below its own icon


class Cards(unittest.TestCase):
    def test_icon_per_kind(self):
        ic = body(WATCH, "static lv_obj_t *alert_icon(")
        self.assertIn('"invite") ? 0xFF3B30', ic)          # red calendar
        self.assertIn('"reply") ? COL_BLUE', ic)           # blue mail
        self.assertIn("LV_SYMBOL_ENVELOPE", ic)
        self.assertIn("lv_image_set_src(im, &icon_watch);", ic)   # binoculars for a watch
        self.assertIn("alert_icon(c, w->type)", WATCH)
        self.assertIn("#define CARD_GAP 14", WATCH)        # a little more between cards

    def test_red_bin_only_while_dragged(self):
        card = body(WATCH, "static void alert_card(")
        self.assertIn("box(parent, CARD_W, LV_SIZE_CONTENT, 22, COL_DEL)", card)
        self.assertIn("LV_SYMBOL_TRASH", card)
        self.assertIn("lv_obj_set_style_bg_opa(slot, LV_OPA_TRANSP, 0);", card)   # hidden at rest
        cb = body(WATCH, "static void card_cb(")
        self.assertIn("slot_red(slot_of(c), true);", cb)
        self.assertIn("slot_red(slot_of(a->var), false);", body(WATCH, "static void card_back("))

    def test_cards_below_slide_up(self):
        gone = body(WATCH, "static void card_gone(")
        self.assertIn('post_job(J_ACT, s_clear_id, "no");', gone)
        self.assertIn("lv_anim_set_exec_cb(&b, slot_h);", gone)
        self.assertIn("lv_anim_set_values(&b, h, 0);", gone)
        self.assertIn("lv_obj_delete_async(slot);", body(WATCH, "static void slot_gone("))

    def test_squeeze_then_open(self):
        sq = body(WATCH, "static void card_squeeze(")
        self.assertIn("in ? 243 : 256", sq)
        self.assertIn("lv_anim_path_overshoot", sq)
        cb = body(WATCH, "static void card_cb(")
        self.assertIn("card_squeeze(c, true);", cb)

    def test_blurred_pal_behind_the_stack(self):
        bd = body(WATCH, "static void stack_backdrop(bool on)")
        self.assertIn("avatar_pal_blur(s_stack_bg_px, 466)", bd)
        self.assertIn("heap_caps_free(s_stack_bg_px);", bd)   # freed on close
        lo = body(WATCH, "static void list_open(int page)\n{")
        self.assertLess(lo.index("stack_backdrop(page == 3);"), lo.index("avatar_cover(true);"))
        self.assertIn("stack_backdrop(false);", body(WATCH, "static void close_all(void)\n{"))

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
        self.assertIn("watch_idle_close();", tick)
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
        c = body(WATCH, "void watch_idle_close(void)")
        self.assertIn("gp_spring(&s_sw_y, sw_apply, sw_done_close, 0, -466, 0, 0.40f, 0.90f);", c)


if __name__ == "__main__":
    unittest.main()
