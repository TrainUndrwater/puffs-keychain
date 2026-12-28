"""Talking from home (27 Dec): a mic tap or the talk button on home keeps home (the face playing) with
the clear glass bar and its waveform; Messages opens only on the first recognized words (or anything of Puffs' to show),
your blue bubble with them, the rest of your words going in a group at a time with one light tick per group (none at
night, none with haptics off). Nothing recognized: the bar goes, home stays, no empty Messages or bubble.

Logic: talk_home_logic.c is compiled and run here. Presence (preflash): it's in the build and wired into the ask path
(nav.c), the call path (live_chat.c), the bar (voicechat.c), the text tick (ui_micro.c) and the show commands."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
IGNORE, FILL, OPEN_FILL = 0, 1, 2
EV_YOU, EV_PUFFS, EV_EXTRA, EV_AGAIN, EV_SOLO = range(5)


def src(name):
    return (FW / name).read_text()


def func(text, sig):
    """The body of the C function whose definition starts with sig (to its closing brace at column 0)."""
    i = text.index(sig)
    return text[i:text.index("\n}\n", i) + 3]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "th.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "talk_home_logic.c")], check=True)
        lib = cls.lib = ctypes.CDLL(str(so))
        lib.tw_has_words.argtypes = [ctypes.c_char_p]
        lib.tw_has_words.restype = ctypes.c_bool
        lib.tw_on_partial.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_bool, ctypes.c_char_p]
        lib.tw_event_opens.argtypes = [ctypes.c_int, ctypes.c_char_p]
        lib.tw_event_opens.restype = ctypes.c_bool
        lib.tw_home_left.argtypes = [ctypes.c_bool] * 4
        lib.tw_home_left.restype = ctypes.c_bool
        lib.tw_common.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
        lib.tw_common.restype = ctypes.c_size_t
        lib.tw_group_words.argtypes = [ctypes.c_int, ctypes.c_longlong, ctypes.c_longlong]
        lib.tw_words_end.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int]
        lib.tw_words_end.restype = ctypes.c_size_t
        lib.tw_count_words.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
        lib.tw_tick_ok.argtypes = [ctypes.c_longlong, ctypes.c_longlong, ctypes.c_int] + [ctypes.c_bool] * 4
        lib.tw_tick_ok.restype = ctypes.c_bool

    def test_real_words_only(self):
        h = self.lib.tw_has_words
        for t in (b"", b" ", b"...", b" ?", b"-- ,", None):
            self.assertFalse(h(t), t)
        for t in (b"hi", b" 3", b"...ok", "caf\u00e9".encode(), "\u4f60\u597d".encode()):
            self.assertTrue(h(t), t)

    def test_home_and_bar_until_first_words(self):
        p = self.lib.tw_on_partial
        self.assertEqual(p(True, False, True, b""), IGNORE)       # silence: still home
        self.assertEqual(p(True, False, True, b" ..."), IGNORE)   # only punctuation: still home
        self.assertEqual(p(True, False, True, b"What's"), OPEN_FILL)   # the first words open Messages
        self.assertEqual(p(True, True, False, b"What's the"), FILL)    # then fill in place
        self.assertEqual(p(False, False, True, b"words"), IGNORE)      # no turn listening: nothing

    def test_messages_already_open_fills_in_place(self):
        self.assertEqual(self.lib.tw_on_partial(True, True, False, b"hello"), FILL)

    def test_wake_word_or_follow_up_never_opens_on_partials(self):
        self.assertEqual(self.lib.tw_on_partial(True, False, False, b"hello"), IGNORE)

    def test_what_opens_a_waiting_call(self):
        o = self.lib.tw_event_opens
        self.assertFalse(o(EV_YOU, b"  "))
        self.assertTrue(o(EV_YOU, b"hey"))
        self.assertTrue(o(EV_PUFFS, b"Sure"))
        self.assertTrue(o(EV_EXTRA, None))     # a card, draft, list, drawing, note, plan
        self.assertTrue(o(EV_AGAIN, None))     # the say-again line
        self.assertFalse(o(EV_SOLO, b"Can't reach your Mac"))   # never by itself

    def test_leaving_home_before_words_ends_it(self):
        l = self.lib.tw_home_left
        self.assertFalse(l(True, False, False, False))   # resting home
        self.assertTrue(l(False, False, False, False))   # drawer, an app, a panel
        self.assertTrue(l(True, False, True, False))     # Alerts pulled over home
        self.assertTrue(l(True, False, False, True))     # the screen went dark
        self.assertFalse(l(False, True, False, False))   # Messages open: its own rules

    def test_append_only_the_new_part(self):
        c = self.lib.tw_common
        self.assertEqual(c(b"What's the", b"What's the weather"), len(b"What's the"))
        self.assertEqual(c(b"", b"Hi"), 0)
        # a revision keeps only the whole words both agree on
        self.assertEqual(c(b"What's the whether", b"What's the weather"), len(b"What's the"))
        self.assertEqual(c(b"Hello", b"Yellow there"), 0)

    def test_groups_of_one_to_three_words_never_far_behind(self):
        g = self.lib.tw_group_words
        self.assertEqual(g(0, 10_000, 0), 0)
        self.assertEqual(g(5, 100, 0), 0)        # under TW_GROUP_MS since the last group: not yet
        self.assertEqual(g(1, 200, 0), 1)
        self.assertEqual(g(3, 200, 0), 1)
        self.assertEqual(g(9, 200, 0), 3)
        for pending in range(1, 40):             # whatever arrives shows within 600 ms (a group every 200 ms)
            left, t = pending, 0
            while left:
                t += 200
                n = g(left, 200, t)
                if pending <= 9 and t < 400:
                    self.assertLessEqual(n, 3)
                left -= n
            self.assertLessEqual(t, 600, pending)

    def test_word_ends(self):
        t = b"What's the weather like"
        self.assertEqual(self.lib.tw_words_end(t, 0, 1), 6)
        self.assertEqual(self.lib.tw_words_end(t, 6, 2), len(b"What's the weather"))
        self.assertEqual(self.lib.tw_words_end(t, 0, 99), len(t))
        self.assertEqual(self.lib.tw_count_words(t, 6), 3)

    def test_tick_per_insert_rate_limited_none_at_night(self):
        ok = self.lib.tw_tick_ok
        gap = 150
        self.assertTrue(ok(1_000_000, 0, gap, False, False, False, False))
        self.assertFalse(ok(1_100_000, 1_000_000, gap, False, False, False, False))   # 100 ms after: let go
        self.assertTrue(ok(1_150_000, 1_000_000, gap, False, False, False, False))
        self.assertFalse(ok(9_000_000, 0, gap, True, False, False, False))    # night (9:30 PM-7 AM)
        self.assertFalse(ok(9_000_000, 0, gap, False, True, False, False))    # haptics off
        self.assertFalse(ok(9_000_000, 0, gap, False, False, True, False))    # a finger on the glass
        self.assertFalse(ok(9_000_000, 0, gap, False, False, False, True))    # another buzz

    def test_a_turn_from_home_simulated(self):
        """Partials every 0.7 s as GET /partial gives them: Messages opens once, at the first real words; the bubble gets
        a group every 200 ms (the nav tick), each group a tick by the 150 ms rule; at night none."""
        partials = {0: b"", 700: b" ...", 1400: b"What's", 2100: b"What's the weather like",
                    2800: b"What's the weather like tomorrow morning in Springfield"}
        for night in (False, True):
            chat_open, wait, opened_at, shown, target = False, True, None, b"", b""
            last_group, last_tick, ticks, groups = -10_000, -10_000, 0, 0
            for now in range(0, 4000, 100):
                if now in partials:
                    st = self.lib.tw_on_partial(True, chat_open, wait, partials[now])
                    if st == OPEN_FILL:
                        chat_open, wait, opened_at = True, False, now
                    if st != IGNORE:
                        target, came = partials[now], now
                if not chat_open:
                    self.assertEqual(shown, b"")   # never words (or a bubble) on home
                cn = len(shown)
                if target and target.startswith(shown) and len(target) > cn:
                    n = self.lib.tw_group_words(self.lib.tw_count_words(target, cn), now - last_group if cn else 200,
                                                now - came)
                    if n:
                        shown = target[:self.lib.tw_words_end(target, cn, n)]
                        last_group, groups = now, groups + 1
                        if self.lib.tw_tick_ok(now * 1000, last_tick * 1000, 150, night, False, False, False):
                            last_tick, ticks = now, ticks + 1
            self.assertEqual(opened_at, 1400)
            self.assertEqual(shown, partials[2800])
            self.assertEqual(ticks, 0 if night else groups)   # one tick per group by day, none at night


class Presence(unittest.TestCase):
    def test_in_the_build(self):
        self.assertIn('"talk_home_logic.c"', src("CMakeLists.txt"))

    def test_text_tick_uses_the_rule(self):
        t = func(src("ui_micro.c"), "bool ui_micro_text_tick(bool chat_text)")
        self.assertIn("tw_tick_ok(now, at, TEXT_GAP_MS, cam_quiet_now(), haptic_strength() == 0", t)
        self.assertIn("if (chat_text != nav_chat_open()) return false;", t)

    def test_ask_path_waits_for_words(self):
        n = src("nav.c")
        p = func(n, "void nav_chat_partial(const char *text)")
        self.assertIn("tw_on_partial(", p)
        self.assertIn('tw_open_locked("your words")', p)
        self.assertIn("you_pace(text)", p)
        self.assertNotIn("if (voicechat_on()) return;", p)   # v2 no longer drops your live words
        m = src("main.c")
        self.assertRegex(m, r"if \(ask_tap && voicechat_on\(\) && !nav_chat_open\(\) && nav_on_home\(\) && !watch_active\(\)\) nav_talk_home_begin\(\);\s*"
                            r"else nav_talk_home_cancel\(\);\s*nav_chat_listen\(\);")
        self.assertIn("nav_talk_home_log();", m)

    def test_bubble_appends_and_paces(self):
        n = src("nav.c")
        y = func(n, "static void you_set(const char *text)")
        self.assertIn("lv_label_ins_text(s_you, LV_LABEL_POS_LAST, text + cn)", y)
        self.assertIn("if (s_tw_quiet) return;", y)
        self.assertIn("tw_group_words(", func(n, "static void you_pace_step(void)"))
        self.assertIn("you_pace_step();", func(n, "void nav_tick(void)"))
        self.assertIn("you_pace_flush();", func(n, "static void live_solid(void)"))
        self.assertIn("you_pace_flush();", func(n, "void nav_chat_sending(bool on)"))
        self.assertIn("EXT_RAM_BSS_ATTR char s_tw_target[640]", n)   # PSRAM, not internal RAM

    def test_puffs_content_opens_a_waiting_turn(self):
        n = src("nav.c")
        for sig in ("void nav_chat_live_say(const char *more)", "void nav_chat_live_draft(const char *text)",
                    "void nav_chat_live_text(const char *md)", "void nav_chat_live_card(const char *json)",
                    "void nav_chat_live_line(const char *text)",
                    "bool nav_chat_drawing(const char *id, const char *subject, const char *when)"):
            self.assertIn("tw_puffs_shows(", func(n, sig), sig)
        self.assertIn("if (on && !wait) nav_chat_live_open();", func(n, "void nav_chat_live_call(bool on)"))

    def test_call_from_home(self):
        c = src("live_chat.c")
        p = func(c, "bool live_chat_press(const char *from)")
        self.assertIn('bool home = !strcmp(from, "talk") && !talk_about_alert() && !nav_chat_open() && nav_on_home() && !watch_active();', p)
        self.assertLess(p.index("voicechat_call_home(true)"), p.index("voicechat_live(true)"))
        t = func(c, "void live_chat_tick(void)")
        # the "Messages put away" rule stays keyed on s_opened; the 3 s opener never runs for a home call
        self.assertIn('else if (s_opened && !s_sending) { s_you_ended = true; live_stop_by("Messages put away"); }', t)
        self.assertLess(t.index("else if (s_home) {"), t.index("else if (live_busy() && now_ms() - s_since < 3000)"))
        self.assertIn('live_stop_by("left home before any words")', t)
        self.assertIn("!home_hold()) { s_solo_said = true; nav_chat_live_line(SOLO_LINE); }", t)
        self.assertIn("nav_toast(s_why);", t)          # an error on home: a toast over the face
        self.assertIn("nav_talk_home_log();", t)
        w = func(c, "static void words_in(void)")
        self.assertIn("tw_event_opens(you ? TW_EV_YOU : TW_EV_PUFFS, s_bit)", w)
        self.assertIn("if (*w && !on_home) nav_chat_live_you(", w)   # never dictation on home
        self.assertIn('nav_talk_home_open("say again");', func(c, "static void again_task(void *arg)"))
        self.assertIn("!home_hold() && (live_stop_waits", func(c, "bool live_chat_stop(const char *who)"))

    def test_bar_keeps_the_face_playing_on_home(self):
        v = src("voicechat.c")
        r = func(v, "static void rec_begin(bool from_chat, int64_t now)")
        self.assertIn("vc_hold(from_chat);", r)
        self.assertNotIn("sprites_hold(VC_HOLD, true)", r)
        t = func(v, "static void tick(lv_timer_t *tm)")
        self.assertIn("(s_call && !s_hanging && (chat || s_call_home))", t)
        self.assertIn("if (chat) s_in_chat = true;", t)
        self.assertIn("vc_hold(chat);", t)
        self.assertIn("vc_hold(false);", func(v, "static void overlay_off(void)"))
        self.assertIn("if (!on || s_call_home) return;", func(v, "void voicechat_live(bool on)"))

    def test_show_commands_are_silent(self):
        n = src("nav.c")
        self.assertIn('!strcmp(what, "talkbar 1") || !strcmp(what, "talkbar 0") || !strcmp(what, "talkdemo")', n)
        d = func(n, "static bool tdemo_cmd(const char *what)")
        self.assertIn("if (talk_busy() || live_busy()) return false;", d)
        self.assertIn("s_tw_quiet = true;", d)
        tick = func(n, "static void tdemo_tick(lv_timer_t *t)")
        for bad in ("talk_start", "audio_", "haptic", "ui_micro_", "http", "app_post"):
            self.assertNotIn(bad, tick, bad)
        self.assertIn("if (s_demo) db =", src("voicechat.c"))   # a made-up voice, never the mic


if __name__ == "__main__":
    unittest.main()
