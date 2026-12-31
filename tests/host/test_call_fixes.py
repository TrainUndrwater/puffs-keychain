"""The owner's 21 Dec 2:09-2:11 PM call report: "no waveform when I'm talking", a buzz "anytime text is shown" from one
library for both sides, stop "keeps going for a little bit, 1 to 2 seconds" and the waveform "visible on the home screen
for a split second" when Messages closes. Logic compiled and run here; the hooks are checked in the sources."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(d / "vc.so"), str(FW / "voicechat_logic.c"), "-lm"], check=True)
        cls.lib = ctypes.CDLL(str(d / "vc.so"))
        cls.lib.vc_puffs_speaks.argtypes = [ctypes.c_bool, ctypes.c_float]
        cls.lib.vc_puffs_speaks.restype = ctypes.c_bool

    def test_your_voice_shows_while_puffs_is_quiet(self):
        f = self.lib.vc_puffs_speaks
        self.assertFalse(f(True, -90.0))   # OpenAI's track plays silence all call long: that's not Puffs speaking
        self.assertFalse(f(True, -60.0))
        self.assertTrue(f(True, -30.0))    # Puffs heard
        self.assertFalse(f(False, -30.0))
        vc = read("voicechat.c")
        self.assertIn("vc_puffs_speaks(live_puffs_level(&puffs), puffs)", vc)
        self.assertIn("audio_level_dbfs()", vc)   # else the mic, which audio.c measures in a call too
        self.assertIn("s_level = level;", read("audio.c"))


class TextTick(unittest.TestCase):
    def test_one_library_both_sides(self):
        nav = read("nav.c")
        you = body(nav, "static void you_set(const char *text)")
        puffs = body(nav, "static void live_show(void)")
        self.assertIn("ui_micro_text_shown(text, &was, true)", you)
        self.assertIn("ui_micro_text_shown(buf, &s_live_sents, true);", puffs)
        self.assertNotIn("sents >", puffs)   # not only at the end of a sentence any more

    def test_word_count_and_rate_limit(self):
        um = read("ui_micro.c")
        src = body(um, "int ui_text_words(const char *t)")
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "w.c").write_text(src)
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(d / "w.so"), str(d / "w.c")], check=True)
        w = ctypes.CDLL(str(d / "w.so")).ui_text_words
        w.argtypes = [ctypes.c_char_p]
        for s, n in ((b"", 0), (b"Hi", 1), (b"Hi there", 2), (b"Hi there ", 2), (b"one\ntwo three", 3)):
            self.assertEqual(w(s), n, s)
        tick = body(um, "bool ui_micro_text_tick(bool chat_text)")   # (27 Dec: returns whether it ticked)
        gap = int(re.search(r"#define TEXT_GAP_MS (\d+)", um).group(1))
        self.assertGreaterEqual(gap, 60)                    # never closer than 60-80 ms: fast words can't stack buzzes
        self.assertIn("tw_tick_ok(now, at, TEXT_GAP_MS,", tick)   # the gap: let go, never queued (talk_home_logic.c, test_talk_home)
        self.assertIn("cam_quiet_now()", tick)              # 9:30 PM to 7 AM: no ticks
        self.assertIn("haptic_strength() == 0", tick)
        self.assertIn('use_log("live ticks: %u text ticks, %u let go"', read("live_chat.c"))


class Stop(unittest.TestCase):
    def test_hang_up_silences_first(self):
        live = read("live.c")
        stop = body(live, "void live_stop(void)")
        self.assertLess(stop.index("s_mic_shut"), stop.index("atomic_store(&s_stop, true)"))
        self.assertIn("atomic_store(&s_flush, true);", stop)
        self.assertIn("if (atomic_load(&s_stop)) return;   // hung up: nothing more plays", live)
        self.assertIn("while (atomic_load(&s_spk_run) && !atomic_load(&s_stop)) {", live)
        self.assertIn('use_log_keep("live stop: tap to silence %d ms, tap to closed %d ms (%s)"', live)   # and what hung up

    def test_screen_changes_before_the_line_closes(self):
        lc = read("live_chat.c")
        self.assertIn("if (live_busy() && !live_hung()) return;", lc)
        vc = read("voicechat.c")
        act = body(vc, "static void send_act(void)")
        # the button and the bar go first, then Stop sends what's unanswered (out of sight) or hangs up (27 Dec 7:06 PM)
        self.assertLess(act.index("voicechat_hang();"), act.index('live_chat_stop("the stop square");'))
        hang = body(vc, "void voicechat_hang(void)")
        self.assertIn("s_hanging = true;", hang)
        self.assertIn("hide(s_send, true);", hang)
        self.assertIn("(s_call && !s_hanging && (chat || s_call_home))", vc)   # (27 Dec: on home too, till words)
        self.assertIn("s_hanging = false;", body(vc, "void voicechat_live(bool on)"))


class Collapse(unittest.TestCase):
    def test_strip_hides_as_messages_goes_down(self):
        nav = read("nav.c")
        self.assertIn("s_chat_falling = v < s_v[which] && v < 1.0f;", body(nav, "static void apply_sheet(int which, float v)"))
        self.assertIn("bool nav_chat_leaving(void) { return s_chat_falling && s_v[SHEET_CHAT] > 0; }", nav)
        vc = read("voicechat.c")
        self.assertIn("vc_bar_away(was, s_in_chat, nav_chat_leaving(), chat && nav_sheet_covers_home(), s_phase == VC_LEAVE);", vc)
        self.assertIn("hide(s_ov, away);", vc)


if __name__ == "__main__":
    unittest.main()
