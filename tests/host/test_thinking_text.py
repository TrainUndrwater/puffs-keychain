"""Chat haptics. Owner, 17 Dec 5:51 PM: a tap each time a block of text appears. 18 Dec 9:53 AM: no
Thinking vibration at all (too many vibrations while text renders), and the text tap is exactly the
Selection click, once per sentence: rate-limited, never under a finger, not on restored bubbles, and
never both chat and home for the same words."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
U = (FW / "ui_micro.c").read_text()
N = (FW / "nav.c").read_text()
A = (FW / "avatar.c").read_text()


class NoThinking(unittest.TestCase):
    def test_nothing_plays_thinking(self):
        for name, src in (("ui_micro.c", U), ("nav.c", N), ("avatar.c", A)):
            self.assertNotIn('"thinking"', src, name)
            self.assertNotIn("ui_micro_thinking", src, name)


class TextTick(unittest.TestCase):
    def test_is_selection_rate_limited_not_while_touched(self):
        f = U[U.index("bool ui_micro_text_tick(bool chat_text)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("#define TEXT_GAP_MS 150", U)
        self.assertIn("LV_INDEV_STATE_PRESSED;", f)
        self.assertIn("haptic_strength() == 0, finger,", f)   # a finger: let go (tw_tick_ok, test_talk_home)
        self.assertIn('haptic_click("text", false);', f)
        self.assertNotIn("haptic_play_named", f)

    def test_where_text_appears_once(self):
        self.assertIn("if (chat_text != nav_chat_open()) return false;", U)   # only the screen that's showing
        self.assertIn("ui_micro_text_shown(buf, &s_live_sents, true);", N)   # every new word, not each sentence (21 Dec 2:09 PM)
        b = N[N.index("static lv_obj_t *bubble(const char *text, bool you)"):]
        b = b[:b.index("\n}\n")]
        self.assertNotIn("ui_micro_text_tick", b)   # restored bubbles stay quiet

    def test_errors_click(self):   # owner, 18 Dec 10:43 AM: a Mac error's words didn't vibrate
        f = N[N.index("void nav_chat_fail("):]
        f = f[:f.index("\n}\n")]
        self.assertIn("ui_micro_text_tick(true);", f)
        st = A[A.index("void avatar_set_status(const char *text)"):]
        st = st[:st.index("\n}\n")]
        self.assertIn("ui_micro_text_tick(false);", st)

    def test_your_words_click(self):   # 10:43 AM: "my words when they are rendering it also doesn't vibrate"
        y = N[N.index("static void you_set(const char *text)"):]
        y = y[:y.index("\n}\n")]
        self.assertIn("ui_micro_text_shown(text, &was, true)", y)
        h = A[A.index("static void heard_tick(lv_timer_t *t)"):]
        h = h[:h.index("\n}\n")]
        self.assertIn("ui_micro_text_tick(false);", h)

if __name__ == "__main__":
    unittest.main()
