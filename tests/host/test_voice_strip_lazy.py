"""28 Dec (boot-lean 4): the voice strip's picture (~41 KB) and its overlay are made at the first talk press, not by
the first tick after boot; Messages' mic doesn't wait for them."""
import re
import unittest
from pathlib import Path

VC = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "voicechat.c").read_text()


def func(head):
    i = re.search(re.escape(head) + r"[^\n;]*\n\{", VC).start()
    return VC[i:VC.index("\n}\n", i)]


class StripAtFirstTalk(unittest.TestCase):
    def test_tick_builds_no_strip(self):
        t = func("static void tick(lv_timer_t *tm)")
        self.assertNotIn("    build();\n", t)
        self.assertIn("chat_build();", t)

    def test_every_way_up_builds_first(self):
        rb = func("static void rec_begin(bool from_chat, int64_t now)")
        self.assertLess(rb.index("build();"), rb.index("if (!s_built) return;"))
        self.assertLess(rb.index("if (!s_built) return;"), rb.index("lv_obj_move_background(s_ov);"))
        rise = func("void voicechat_rise(void)")
        self.assertLess(rise.index("build();"), rise.index("rise_begin("))
        self.assertIn("if (!s_built) return;", rise)

    def test_messages_mic_independent(self):
        self.assertIn("if (s_chat_built || !s_sheet) return;", func("static void chat_build(void)"))

    def test_timed(self):
        self.assertIn('"vchat: strip built at the first talk in %d us"', func("static void build(void)"))


if __name__ == "__main__":
    unittest.main()
