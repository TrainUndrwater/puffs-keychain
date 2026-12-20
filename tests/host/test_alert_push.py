"""Owner, 17 Dec 4:09 PM: an alert chosen in the alerts list or stack opens like an iOS push: Messages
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
        self.assertIn("lv_obj_set_style_translate_x(s_chat_sheet, 466 - v, 0);", e)
        self.assertIn("s_push_under(-v);", e)
        self.assertIn("!s_pushing;", body(NAV, "bool nav_chat_settled(void)"))

    def test_alerts_use_it(self):
        o = body(WATCH, "static void open_alert_messages(const char *id)")
        self.assertIn("if (s_view == W_NONE || !nav_chat_push(push_under, push_done)) {", o)
        self.assertIn("close_all();", body(WATCH, "static void push_done(void)"))
        u = body(WATCH, "static void push_under(int32_t x)")
        self.assertIn("lv_obj_set_style_translate_x(s_list, x, 0);", u)


if __name__ == "__main__":
    unittest.main()
