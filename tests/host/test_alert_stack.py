"""The alert stack (owner, 11 Dec 8:13, from the approved mockup): the badge opens
rounded cards; a card follows a sideways drag and is cleared past half its width
(springs back under); a tap opens only that alert in Messages with three buttons
that suit its type, the third always Ask, which opens the mic."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WATCH = (ROOT / "firmware/main/watch.c").read_text()
NAV = (ROOT / "firmware/main/nav.c").read_text()
MAIN = (ROOT / "firmware/main/main.c").read_text()
CARD_W = int(re.search(r"#define CARD_W\s+(\d+)", WATCH).group(1))


def body(src, start, end):
    i = src.index(start)
    return src[i:src.index(end, i + len(start))]


def should_clear(dx):   # card_should_clear, as written
    return abs(dx) > CARD_W // 2


class AlertStackTest(unittest.TestCase):
    def test_badge_opens_the_stack(self):
        self.assertIn("static void badge_cb(lv_event_t *e) { (void)e; open_alert_stack(); }", WATCH)
        self.assertIn("list_open(3)", WATCH)
        page = body(WATCH, "if (s_list_page == 3) {", "} else if (s_list_page == 0) {")
        self.assertIn('page_title(s_list, "Alerts", false);', page)
        self.assertIn("alert_card(s_list, &s_d.items[i]);", page)
        self.assertIn("You're all caught up", page)

    def test_cards_look(self):
        card = body(WATCH, "static void alert_card(", "\n}\n")
        self.assertIn("box(slot, CARD_W, LV_SIZE_CONTENT, 22, AC_FILL)", card)   # rounded, the mockup grey (10:26)
        self.assertIn("lv_obj_set_style_margin_bottom(slot, CARD_GAP, 0);", card)   # apart (10 px, the mockup)
        self.assertIn("LV_ALIGN_LEFT_MID", card)                                   # the dot in the middle
        self.assertIn("lv_obj_remove_flag(c, LV_OBJ_FLAG_GESTURE_BUBBLE);", card)  # a drag isn't "close"
        self.assertLessEqual(CARD_W, 466 - 2 * 30)

    def test_drag_follows_the_finger(self):
        cb = body(WATCH, "static void card_cb(", "\nstatic void card_free_cb")
        pressing = body(cb, "code == LV_EVENT_PRESSING", "} else if ((code == LV_EVENT_RELEASED")
        self.assertIn("card_x(c, dx);", pressing)   # 1:1, no scaling
        self.assertIn("lv_obj_remove_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);", pressing)

    def test_half_width_threshold_both_ways(self):
        self.assertIn("static bool card_should_clear(int dx) { return LV_ABS(dx) > CARD_W / 2; }", WATCH)
        for dx in (CARD_W // 2 + 1, -(CARD_W // 2 + 1), CARD_W):
            self.assertTrue(should_clear(dx), dx)
        for dx in (0, 40, -40, CARD_W // 2, -(CARD_W // 2)):
            self.assertFalse(should_clear(dx), dx)
        rel = body(WATCH, "if (card_should_clear(s_cd.dx)) {", "\n    } else if (code == LV_EVENT_CLICKED")
        self.assertIn("card_fly(c, s_cd.dx, s_cd.dx > 0 ? 520 : -520, true);", rel)   # flies off
        self.assertIn("card_fly(c, s_cd.dx, 0, false);", rel)                          # springs back
        gone = body(WATCH, "static void card_gone(", "\nstatic void card_back")
        self.assertIn('post_job(J_ACT, s_clear_id, "no");', gone)                     # cleared, not snoozed

    def test_tap_opens_only_that_alert(self):
        cb = body(WATCH, "static void card_cb(", "\nstatic void card_free_cb")
        self.assertIn("code == LV_EVENT_CLICKED && s_cd.c == c && !s_cd.h && !s_cd.v", cb)
        self.assertIn("lv_timer_create(card_open_timer, 150, NULL)", cb)   # after the squeeze (9:36)
        self.assertIn("open_alert(id);", body(WATCH, "static void card_open_timer(", "\n}\n"))
        post = body(WATCH, "static void post_alerts(void)", "\n}\n")
        self.assertIn("if (!*s_open_alert || !nav_chat_open() || talk_busy()) return;", post)
        self.assertIn('nav_chat_alert3(id, q, no, yes, "Ask")', post)

    def test_three_buttons_per_type(self):
        words = body(WATCH, "static void alert_words(", "\n}\n")
        want = {"invite": ("Decline", "Accept"), "reply": ("Skip", "Draft reply"), "todo": ("Snooze", "Done"),
                "watch": ("Stop watching", "Got it")}
        for t, (no, yes) in want.items():
            self.assertRegex(words, rf'"{t}"\)\)\s*{{ \*no = "{no}";\s*\*yes = "{yes}"; }}')
        self.assertRegex(words, r'else\s*{ \*no = "No";\s*\*yes = "Yes"; }')   # a yes/no question
        alert3 = body(NAV, "bool nav_chat_alert3(", "\nbool nav_chat_take_tap")
        self.assertIn("chat_pill(row, id, no, 0xFF453A)", alert3)     # red
        self.assertIn("chat_pill(row, id, yes, 0x30D158)", alert3)    # green
        self.assertIn("chat_pill(row, id, ask, 0x3A3A3C)", alert3)    # grey Ask
        self.assertIn("LV_FLEX_FLOW_ROW_WRAP", alert3)                # "Stop watching" can wrap

    def test_ask_opens_the_mic(self):
        tap = body(MAIN, "case EV_CHAT_TAP:", "talk_start_text(word, tid)")
        self.assertIn('if (!strcmp(word, "Ask"))', tap)
        self.assertIn("app_post(EV_PTT_START, 3);", tap)
        pill = body(NAV, "static void chat_pill_cb(", "\nstatic void chat_pill(")
        self.assertIn('strcmp(p->word, "Ask") ? lv_obj_get_child_count(p->row) : 0', pill)   # answers stay


if __name__ == "__main__":
    unittest.main()
