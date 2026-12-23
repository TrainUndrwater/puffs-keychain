"""Call drafts (owner, 21 Dec 7:04 PM: "it actually gives a draft of the email in chat"): the Mac's D frame becomes one
whole Puffs bubble with one tick; and cut-ins count only while Puffs is still heard."""
import pathlib
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda n: (FW / n).read_text()


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class CallDrafts(unittest.TestCase):
    def test_d_frame_kept_whole(self):
        f = body(rd("live.c"), "static void on_frame(void *arg, char type, const char *p, size_t n)")
        self.assertIn("type == 'D' && n", f)
        self.assertIn("if (n > 4000) n = 4000;", f)
        self.assertIn("free(atomic_exchange(&s_draft, c));", f)
        self.assertIn("free(live_draft());", rd("live.c"))   # nothing left from the call before

    def test_one_whole_bubble_one_tick(self):
        self.assertIn("if (draft) { nav_chat_live_draft(draft); free(draft); }", rd("live_chat.c"))
        f = body(rd("nav.c"), "void nav_chat_live_draft(const char *text)")
        self.assertIn("bubble(text, false);", f)
        self.assertEqual(f.count("ui_micro_text_tick(true);"), 1)
        self.assertNotIn("nav_chat_live_say", f)   # never streamed word by word
        self.assertLess(f.index("bsp_display_lock(-1);"), f.index("bubble(text, false);"))

    def test_cut_in_only_while_puffs_is_heard(self):
        self.assertIn("if (s_puffs[0] && live_speaking()) live_note_cut_in();", rd("live_chat.c"))
        self.assertNotIn("if (s_puffs[0]) live_note_cut_in();", rd("live_chat.c"))


class ClipRoomLogged(unittest.TestCase):   # 21 Dec 7:05 PM: a tapped card never played and the log had nothing
    def test_no_room_is_in_the_log(self):
        c = rd("camplay.c")
        self.assertIn('use_log("camera clip: no room to play %d px (PSRAM largest %u KB)"', c)
        self.assertIn('use_log("camera clip: no room, the still stays', c)
        self.assertIn('use_log("camera clip: gave up after %d tries', rd("cam_alert.c"))


if __name__ == "__main__":
    unittest.main()
