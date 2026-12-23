"""Silent and sound-on turns in Messages look the same (owner, 22 Dec 9:23 PM: "chat on silent uses a different waveform
and coloring and whatnot on silent vs on audio mode. this is confusing"). Only the sound differs."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
VC = (FW / "voicechat.c").read_text()
NAV = (FW / "nav.c").read_text()


def body(src, head):
    b = src[src.index(head):]
    return b[:b.index("\n}\n")]


class OneLook(unittest.TestCase):
    def test_button_label_and_end_dont_depend_on_the_call(self):
        look = body(VC, "static void call_look(bool on)")
        # every look line but the touch-through one is the same whatever `on` is
        lines = [l for l in look.splitlines()[2:] if "CLICKABLE" not in l]
        self.assertFalse([l for l in lines if re.search(r"\bon\b", l)], lines)
        rb = body(VC, "static void rec_begin(bool from_chat, int64_t now)")
        self.assertIn("hide(s_listen, true);", rb)
        re_ = body(VC, "static void rec_end(int64_t now)")
        self.assertEqual(re_.count("leave_begin(now);"), 2)                  # a call's end and a turn's end: the same way out
        self.assertNotIn("wave", re_)

    def test_no_silent_branch_in_messages(self):
        for src in (VC, body(NAV, "static void you_typing(void)"), body(NAV, "static void you_set(const char *text)")):
            self.assertNotIn("audio_incognito", src)
        self.assertIn("s_you_dots = typing_dots_c(lv_obj_get_parent(s_you), 0xFFFFFF, false);", body(NAV, "static void you_typing(void)"))


if __name__ == "__main__":
    unittest.main()
