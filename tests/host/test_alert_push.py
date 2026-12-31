"""17 Dec: an alert chosen in the alerts list or stack opens like an iOS push: Messages
in from the right, 250 ms ease-out (the Haptics slide), the alerts moving off left with it; the alert's
bubble and buttons wait until it's in (nav_chat_settled)."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()
WATCH = (FW / "watch.c").read_text()


def body(src, sig):
    b = src[src.index(sig):]
    return b[:b.index("\n}\n")]


class AlertPush(unittest.TestCase):
    def test_push(self):
        p = body(NAV, "bool nav_chat_push(")
        for part in ("lv_anim_set_duration(&a, 250);", "lv_anim_path_ease_out", "apply_sheet(SHEET_CHAT, 1.0f);"):
            self.assertIn(part, p)
        e = body(NAV, "static void push_exec(void *o, int32_t v)")
        self.assertIn("lv_obj_set_style_translate_x(s_open_back ? s_open_back : s_chat_sheet, 466 - v, 0);", e)
        self.assertIn("s_push_under(-v);", e)
        self.assertIn("!s_pushing;", body(NAV, "bool nav_chat_settled(void)"))

    def test_alerts_use_it(self):
        o = body(WATCH, "static void open_alert_messages(const char *id)")
        self.assertIn("if (s_view == W_NONE || !nav_chat_push(push_begin, push_under, push_done, NULL)) {", o)
        self.assertIn("close_all();", body(WATCH, "static void push_done(void)"))
        u = body(WATCH, "static void push_under(int32_t x)")
        self.assertIn("lv_obj_set_style_translate_x(s_list, x, 0);", u)
        self.assertNotRegex(u, r"s_pull_cover,|pull_cover_sync\(")   # it keeps home's screen from being drawn under the two pictures

    def test_the_card_is_in_before_it_moves(self):   # 31 Dec: it came 1-2 s after Messages had landed
        p = body(NAV, "bool nav_chat_push(")
        order = ["nav_chat_card_now(card);", "scroll_newest_ms(0);", "begin();", "open_shot_make(bands, false);", "apply_sheet(SHEET_CHAT, 1.0f);", "lv_anim_start(&a);"]
        at = [p.index(x) for x in order]
        self.assertEqual(at, sorted(at))
        n = (FW / "now.c").read_text()
        t = body(n, "static void tap_go(void *u)")
        self.assertLess(t.index("card_words()"), t.index("watch_push_messages(j)"))
        self.assertNotIn("s_wx_due", n)
        self.assertIn("open_shot_drop();", body(NAV, "static void push_end(lv_anim_t *a)"))
        self.assertIn("close_lift_end(false);", body(WATCH, "static void push_done(void)\n"))


if __name__ == "__main__":
    unittest.main()
