"""Tell Puffs: Stop means "I'm done"
A Stop while your words are unanswered quiets the mic, sends what was kept and waits (at most 10 s) for the
answer; a second Stop hangs up. A call where you spoke and no words came back says so. Remote test steps give way to
the owner for 2 minutes after a touch, a button, the dock or a call."""
import ctypes
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731
CAP, QUIET = 65536, 3200


class Early(ctypes.Structure):
    _fields_ = [("buf", ctypes.POINTER(ctypes.c_int16)), ("cap", ctypes.c_uint32), ("r", ctypes.c_uint32),
                ("n", ctypes.c_uint32), ("quiet", ctypes.c_uint32), ("behind", ctypes.c_uint32),
                ("most", ctypes.c_uint32), ("lost", ctypes.c_uint32), ("floor_db", ctypes.c_float), ("heard", ctypes.c_bool), ("chime", ctypes.c_bool),
                ("spoke", ctypes.c_bool), ("run", ctypes.c_uint32), ("run_voice", ctypes.c_uint32), ("run_quiet", ctypes.c_uint32), ("before", ctypes.c_uint32), ("hush", ctypes.c_uint32), ("at_up", ctypes.c_uint32)]


class Compiled(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "t.so"
        g = read("owner_guard.c")
        i = g.index("bool owner_guard_logic")
        guard = pathlib.Path(cls.tmp.name) / "guard.c"
        guard.write_text('#include "owner_guard.h"\n' + g[i:g.index("\n}\n", i) + 3])
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(FW), "-o", str(so),
                        str(FW / "live_logic.c"), str(guard), "-lm"], check=True)
        c = cls.c = ctypes.CDLL(str(so))
        c.live_stop_sends.restype = c.live_send_done.restype = c.owner_guard_logic.restype = ctypes.c_bool
        c.live_stop_fresh.restype = ctypes.c_bool
        c.live_stop_fresh.argtypes = [ctypes.c_int, ctypes.c_longlong, ctypes.c_longlong, ctypes.c_int]
        c.live_stop_sends.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_bool, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint]
        c.live_send_done.argtypes = [ctypes.c_longlong, ctypes.c_uint, ctypes.c_uint, ctypes.c_bool, ctypes.c_longlong, ctypes.c_bool]
        c.owner_guard_logic.argtypes = [ctypes.c_int64] * 3
        c.live_stop_waits.restype = c.live_send_over.restype = c.live_stop_once.restype = ctypes.c_bool
        c.live_stop_once.argtypes = [ctypes.c_bool, ctypes.c_bool]
        c.live_stop_waits.argtypes = [ctypes.c_bool, ctypes.c_bool]
        c.live_send_over.argtypes = [ctypes.c_longlong]
        c.live_early.restype = ctypes.c_size_t
        c.live_early.argtypes = [ctypes.POINTER(Early), ctypes.POINTER(ctypes.c_int16), ctypes.c_size_t, ctypes.c_bool,
                                 ctypes.POINTER(ctypes.c_int16)]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def sends(self, speaking=False, sending=False, utt=0, yt=0, pt=0, fresh=True):
        return self.c.live_stop_sends(speaking, sending, fresh, utt, yt, pt)

    def test_noises_nobody_will_answer_keep_no_line_open(self):   # 30 Dec: 6 heard, 2 said, 2 answered: 11 s for nothing
        fresh = lambda *a: self.c.live_stop_fresh(900, *a)
        self.assertFalse(self.sends(utt=6, yt=2, pt=2, fresh=fresh(6000, 7000, 0)))    # the last sound 6 s ago
        self.assertFalse(self.sends(utt=6, yt=2, pt=2, fresh=fresh(3000, 1000, 0)))    # before Puffs' last words
        self.assertTrue(self.sends(utt=6, yt=2, pt=2, fresh=fresh(1000, 7000, 0)))     # said just now: its answer is awaited
        self.assertTrue(self.sends(utt=6, yt=2, pt=2, fresh=fresh(9000, 7000, 400)))   # kept and not sent yet
        self.assertTrue(self.sends(utt=1, fresh=fresh(1500, -1, 0)))                   # the first thing said
        self.assertTrue(self.sends(utt=6, yt=3, pt=2, fresh=False))                    # words that came back, unanswered: always

    def test_a_noise_just_before_stop_is_no_question(self):   # 30 Dec: 3 and 6 heard, 1 said, 1 answered: 10 s more each
        fresh = self.c.live_stop_fresh
        self.assertFalse(self.sends(utt=3, yt=1, pt=1, fresh=fresh(120, 300, 9000, 0)))
        self.assertTrue(self.sends(utt=3, yt=1, pt=1, fresh=fresh(400, 300, 9000, 0)))
        self.assertTrue(self.sends(utt=3, yt=1, pt=1, fresh=fresh(0, 300, 9000, 200)))      # kept and not sent yet: always

    def test_stop_sends_your_unanswered_words(self):
        self.assertTrue(self.sends(utt=1))                 # before the line is up: you spoke, nothing came back yet
        self.assertTrue(self.sends(utt=1, yt=1))           # just after up / mid-sentence: heard, not yet answered
        self.assertTrue(self.sends(utt=2, yt=1, pt=1))     # a second thing said after a reply

    def test_stop_while_puffs_looks_it_up_waits_for_the_answer(self):
        # "one sec", then Stop: the call hung up while a Tell Puffs note was still being made, so the confirmation
        # never came and the note lost its why. A lookup under way is waited for, even after Puffs has answered.
        self.assertTrue(self.c.live_stop_waits(False, True))
        self.assertFalse(self.c.live_stop_waits(True, True))     # a second Stop: never waits twice (live_stop_once)
        self.assertFalse(self.c.live_stop_waits(False, False))   # no lookup: the rules below
        self.assertFalse(self.c.live_send_over(59999))
        self.assertTrue(self.c.live_send_over(60000))           # the ceiling, however long the lookup
        t = read("live_chat.c")
        stop = t[t.index("bool live_chat_stop("):t.index("\n}\n", t.index("bool live_chat_stop("))]
        self.assertIn("live_stop_waits(s_sending, looking) || live_stop_sends(", stop)
        tick = t[t.index("if (s_sending && live_busy() && !live_hung())"):]
        tick = tick[:tick.index("words_in();")]
        self.assertIn("if (live_state() == LIVE_LOOKING) {", tick)
        self.assertIn("s_send_at = now_ms(); s_send_pt = pt; s_spoke_at = 0;", tick)
        self.assertNotIn("live_speaking()", tick)   # nothing of the answer is heard after Stop: its words time it
        self.assertLess(tick.index("LIVE_LOOKING"), tick.index("live_send_done("))
        self.assertIn('live_send_over(now_ms() - s_send_first)', tick)

    def test_stop_hangs_up_otherwise(self):
        self.assertFalse(self.sends())                     # nothing said
        self.assertFalse(self.sends(utt=1, yt=1, pt=1))    # after a reply: answered
        self.assertFalse(self.sends(speaking=True, utt=1)) # Puffs talking: the press hangs up as now
        self.assertFalse(self.sends(sending=True, utt=1))  # sent already: never sends twice

    def test_the_call_waits_for_the_answer_to_start_at_most_ten_seconds(self):
        d = self.c.live_send_done   # (since Stop, Puffs' turns at Stop, now, speaking, quiet since it spoke, it has spoken)
        self.assertFalse(d(500, 0, 0, False, 0, False))         # nothing back yet
        self.assertFalse(d(9999, 0, 0, False, 0, False))
        self.assertTrue(d(10000, 0, 0, False, 0, False))        # never started: 10 s, then it ends (and says so)
        self.assertFalse(d(3000, 0, 1, True, 0, True))          # answering
        self.assertFalse(d(3000, 0, 1, False, 300, True))       # a pause inside the answer
        self.assertTrue(d(4000, 0, 1, False, 800, True))        # answered, then quiet

    def test_an_answer_that_started_finishes_past_ten_seconds(self):
        d = self.c.live_send_done   # "no answer 10 s after Stop" hung up while the answer was spoken
        self.assertFalse(d(12000, 0, 0, True, 0, True))         # started (speaking) before its words counted
        self.assertFalse(d(25000, 0, 1, True, 0, True))
        self.assertTrue(d(30000, 0, 1, True, 0, True))          # the ceiling

    def test_three_seconds_kept_while_connecting_all_go_out_after_stop(self):
        # Stop while still connecting, with 3 s kept: the mic is quiet (zeros) from Stop, and every kept sample still goes
        buf = (ctypes.c_int16 * CAP)()
        e = Early(buf=ctypes.cast(buf, ctypes.POINTER(ctypes.c_int16)), cap=CAP)
        out = (ctypes.c_int16 * 320)()
        voice = (ctypes.c_int16 * 320)(*[(8000 if (k // 20) % 2 else -8000) for k in range(320)])
        quiet = (ctypes.c_int16 * 320)()
        for _ in range(150):                               # 3 s of speech, the line not up
            self.c.live_early(ctypes.byref(e), voice, 320, False, out)
        kept = e.n
        self.assertGreater(kept, 16000 * 2.9)
        sent_voice = 0
        for _ in range(16000 * 6 // 320):                  # Stop: zeros from here; the line comes up
            k = self.c.live_early(ctypes.byref(e), quiet, 320, True, out)
            sent_voice += sum(1 for j in range(k) if out[j] != 0)
        self.assertEqual(e.n, 0)
        self.assertEqual(e.lost, 0)
        self.assertEqual(sent_voice, 150 * 320)            # every voiced sample of the 3 s went out

    def test_owner_guard_two_minutes(self):
        g = self.c.owner_guard_logic
        self.assertFalse(g(1_000_000, 0, 0))               # never used
        self.assertTrue(g(1_000_000, 1_000_000 - 1000, 0)) # a button a second ago
        self.assertTrue(g(1_000_000, 0, 1_000_000 - 119_000))   # a touch 119 s ago
        self.assertFalse(g(1_000_000, 1_000_000 - 120_000, 0))


def body(src, sig):
    i = src.index(sig)
    return src[i:src.index("\n}\n", i) + 3]


class StopOnce(unittest.TestCase):
    """27 Dec: Stop had to be pressed several times in Messages. The log: Stop while Puffs was looking it
    up went to Sending (the bar, the square and Puffs' voice stayed ~6 s); the second press hung up. Now one press is
    the end for the owner: the square acts on the press, the bar goes, mic and speaker go quiet at once, and the line
    stays out of sight only until the answer (and its note) is in."""

    @classmethod
    def setUpClass(cls):
        cls.vc, cls.lc, cls.live = read("voicechat.c"), read("live_chat.c"), read("live.c")

    def test_the_square_acts_on_the_press(self):
        cb = body(self.vc, "static void send_cb(")
        press = cb[cb.index("if (code == LV_EVENT_PRESSED && s_call)"):]
        press = press[:press.index("\n")]
        self.assertIn("send_act();", press)            # no release, slide or scroll in between
        self.assertIn("ui_haptic_tap();", press)
        self.assertIn("lv_obj_add_event_cb(s_send, send_cb, LV_EVENT_PRESSED, NULL);", self.vc)
        self.assertIn("#define VC_SEND_HIT 13", self.vc)   # 68 px square + 13 a side: a 94 px hit box (>= 60)

    def test_the_bar_goes_before_anything_else(self):
        act = body(self.vc, "static void send_act(void)")
        self.assertLess(act.index("voicechat_hang();"), act.index("live_chat_stop("))
        stop = body(self.lc, "bool live_chat_stop(const char *who)")
        self.assertLess(stop.index("voicechat_hang();"), stop.index("live_finish()"))   # the talk button's Stop too
        self.assertLess(stop.index("voicechat_hang();"), stop.index("live_stop_by(who)"))
        hang = body(self.vc, "void voicechat_hang(void)")
        self.assertIn("if (!s_call || s_hanging) return;", hang)
        self.assertIn("timer_resume();", hang)
        self.assertIn("(s_call && !s_hanging && (chat || s_call_home))", self.vc)   # the strip leaves on that tick

    def test_stop_that_sends_is_silent_at_once(self):
        fin = body(self.live, "bool live_finish(void)")
        for k in ("s_mic_quiet, true", "s_spk_mute, true", "s_flush, true", "s_loud_at, 0"):
            self.assertIn(k, fin)
        spk = body(self.live, "static void speaker_task(void *arg)")
        mute = spk[spk.index("if (atomic_load(&s_spk_mute)) {"):]
        mute = mute[:mute.index("continue;")]
        self.assertIn("memset(out, 0, sizeof(out));", mute)   # silence plays; what came is dropped
        self.assertIn("s_ring.r", mute)
        self.assertIn("atomic_store(&s_again_n, 0);", mute)   # no say-again line either
        self.assertIn("atomic_load(&s_spk_mute) ||", body(self.live, "bool live_again_play("))
        self.assertIn('use_log_keep("live stop: tap to quiet %d ms, line closed %d ms after, in the background"', self.live)
        self.assertIn("atomic_store(&s_spk_mute, false);", self.live)   # each call starts heard

    def test_stop_twice_in_a_row(self):
        self.assertTrue(self.c_once(True, True))            # sent, awaiting: a second Stop changes nothing
        self.assertFalse(self.c_once(False, False))         # not sent: Stop as ever
        self.assertFalse(self.c_once(False, True))
        stop = body(self.lc, "bool live_chat_stop(const char *who)")
        once = stop[stop.index("live_stop_once("):]
        once = once[:once.index("}")]
        self.assertIn("return true;", once)
        self.assertNotIn("live_stop", once.replace("live_stop_once", ""))   # no hang-up, nothing back on
        act = body(self.vc, "static void send_act(void)")
        self.assertIn("if (s_hanging) return;", act)        # the square, pressed again while it closes
        again = body(self.lc, "void live_chat_again(void)")
        self.assertIn("!s_sending && live_hush()", again)   # the talk button: no cut-in on a call already stopped

    def test_stop_during_a_slow_hang_up(self):
        # weak Wi-Fi: the line takes seconds to close. The screen already moved on (s_hanging, live_hung's early
        # return); Messages put away meanwhile doesn't cut the answer short
        tick = body(self.lc, "void live_chat_tick(void)")
        self.assertIn("else if (s_opened && !s_sending) { s_you_ended = true; live_stop_by(\"Messages put away\"); }", tick)
        self.assertIn("if (live_busy() && !live_hung()) return;", tick)
        self.assertIn("if (!failed && !s_sending) audio_chime(false);", tick)   # no end chime seconds after the press

    def test_stop_during_row_fill(self):
        # Messages adds its older rows ~1.6 s after it opens (msg-rows-first): rows go into the sheet, the square is on
        # the top layer's bar; a press there never reaches the rows, and acting on the press needs no CLICKED that a
        # re-layout could cancel
        self.assertIn("s_ov = lv_obj_create(lv_layer_top());", self.vc)
        self.assertIn("lv_obj_remove_flag(s_send, LV_OBJ_FLAG_SCROLL_CHAIN);", self.vc)
        cb = body(self.vc, "static void send_cb(")
        self.assertLess(cb.index("LV_EVENT_PRESSED && s_call"), cb.index("LV_EVENT_RELEASED"))

    def c_once(self, a, b):
        if not hasattr(StopOnce, "_so"):
            d = tempfile.mkdtemp()
            so = pathlib.Path(d) / "o.so"
            subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(so), str(FW / "live_logic.c"), "-lm"],
                           check=True)
            StopOnce._so = ctypes.CDLL(str(so))
            StopOnce._so.live_stop_once.restype = ctypes.c_bool
            StopOnce._so.live_stop_once.argtypes = [ctypes.c_bool, ctypes.c_bool]
        return StopOnce._so.live_stop_once(a, b)


class ScreenPassStaysCancelled(unittest.TestCase):
    """Harness review, 26 Dec: an aborted pass re-armed itself and needed only 2 idle minutes, dock or not."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        src = read("screen_pass.c")
        i = src.index("int screen_pass_may_start(")
        f = pathlib.Path(cls.tmp.name) / "m.c"
        f.write_text("#include <stdbool.h>\n#include <stdint.h>\n" + src[i:src.index("\n}\n", i) + 3])
        so = pathlib.Path(cls.tmp.name) / "m.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Werror", "-o", str(so), str(f)], check=True)
        cls.c = ctypes.CDLL(str(so))
        cls.c.screen_pass_may_start.argtypes = [ctypes.c_int64, ctypes.c_bool]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_never_off_the_charger(self):
        self.assertEqual(self.c.screen_pass_may_start(1000, True), -1)

    def test_never_more_than_ten_minutes_after_arming(self):
        self.assertEqual(self.c.screen_pass_may_start(10 * 60 * 1000, False), 0)
        self.assertEqual(self.c.screen_pass_may_start(10 * 60 * 1000 + 1, False), -2)

    def test_an_abort_cancels_it_for_good(self):
        p = read("screen_pass.c")
        t = p[p.index("static void st_task(void *arg)"):]
        self.assertNotIn("s_armed = true", t[:t.index("\n}\n")])          # never re-armed by itself
        poll = p[p.index("void screen_pass_poll(void)"):]
        self.assertIn("screen_pass_may_start(esp_timer_get_time() / 1000 - s_armed_at, app_on_battery())", poll)
        self.assertIn("if (verdict < 0) { s_armed = false;", poll)


class Wiring(unittest.TestCase):
    def test_no_line_says_sending(self):   # (30 Dec)
        for f in FW.glob("*.c"):
            self.assertNotIn('line_locked("Sending', f.read_text(), f.name)

    def test_every_buzz_stops_on_time(self):
        h = read("haptic.c")
        self.assertIn("{ int plan = 0; for (int i = 0; i < q->n; i++) plan += q->s[i].ms; wd_arm(wm >= 0 ? s_wm_ms[wm] + 4 : plan); }", h)
        self.assertIn("if ((uint32_t)(uintptr_t)arg != s_buzz_n) return;", h)            # never the next buzz
        self.assertIn("i2c_master_transmit(s_dev, (const uint8_t[]){ DA_TOP_CTL2, 0 }, 2, 2)", h)   # never blocks esp_timer
        self.assertIn("if (!ok && ++s_wd_tries < 6) esp_timer_start_once(s_wd, 5000);", h)
        self.assertIn("if (s_wd_fired) { done = i + 1; break; }", h)
        self.assertIn("bool text_tick = haptic_quick(name);", h)                          # every repeated tick rests
        self.assertIn('card read %s', h)
        self.assertIn("I2C %d calls, %d failed (first %s on 0x%02x, SDA/SCL %d%d), %d ms in all, slowest %d ms", h)      # what a slow buzz waited on
        self.assertIn("i2c_note(t, e, reg);", h)
        self.assertIn("haptic I2C: first failure since boot at %d s up", h)

    def test_a_hang_up_says_what_it_left_unsent(self):
        self.assertIn("if (s_on && !s_sending) s_send_unsent = live_kept_ms();", read("live_chat.c"))
        self.assertIn("int live_kept_ms(void) { return atomic_load(&s_busy) ? live_early_ms(&s_early) : 0; }", read("live.c"))

    def test_the_stop_square_and_a_second_press_go_through_live_chat_stop(self):
        v = read("voicechat.c")
        self.assertIn('live_chat_stop("the stop square");', v)
        c = read("live_chat.c")
        self.assertIn('else live_chat_stop("a second press");', c)
        self.assertIn("live_finish()", c)
        self.assertIn("nav_chat_stopped();", c)
        self.assertNotIn("…", c[c.index("bool live_chat_stop("):c.index("void live_chat_again(void)")])

    def test_the_mic_goes_quiet_but_what_was_kept_still_goes(self):
        s = read("live.c")
        self.assertIn("live_early(&s_early, q ? hush : x, n,", s)
        self.assertIn("atomic_store(&s_mic_quiet, false);", s)   # each call starts listening

    def test_a_start_stop_on_purpose_ends_quietly(self):
        # 27 Dec: an intended start-stop must not look broken: no line, no error cue, home stays
        c = read("live_chat.c")
        self.assertNotIn("didn't get saved", c)
        self.assertIn("if (s_you_ended && !s_any) s_why[0] = 0;", c)
        stop = c[c.index("bool live_chat_stop("):c.index("void live_chat_again(void)")]
        self.assertIn("if (s_on) s_you_ended = true;", stop)                           # Stop, a second press
        self.assertIn('{ s_you_ended = true; live_stop_by("Messages put away"); }', c)  # Messages closed
        self.assertIn('s_you_ended = true;\n            live_stop_by("left home before any words");', c)
        self.assertIn("s_you_ended = false;", c[c.index("s_opened = s_any = s_prop_wait = false;"):][:80])  # each call
        end = c[c.index("if (s_you_ended && !s_any) s_why[0] = 0;"):]
        self.assertLess(end.index("s_why[0] = 0;"), end.index("bool failed = s_why[0] && !s_any;"))  # before the error cue
        # a failure you didn't end yourself (network, call not ready) still shows its line
        self.assertIn("nav_chat_live_fail(s_why);", c)
        self.assertIn('use_log_keep("tell puffs: from %s, spoke %u, heard %u, shown %u, answered %u, stop %s%s, unsent at stop %d ms"', c)

    def test_every_hang_up_says_what_did_it(self):
        self.assertIn("tap to closed %d ms (%s)", read("live.c"))
        self.assertIn('live_stop_by("Messages put away")', read("live_chat.c"))
        self.assertIn("live_stop_by(\"a video's sound\")", read("watch.c"))

    def test_remote_steps_give_way_to_the_owner(self):
        m = read("main.c")
        self.assertEqual(m.count('owner_mark("button");'), 2)
        self.assertIn('owner_mark(p.usb ? "dock" : "undock")', m)
        self.assertIn('owner_mark("call");', read("live_chat.c"))
        s = read("sync.c")
        self.assertIn('if (strncmp(what, "camera ", 7) && owner_guard_refuse(what))', s)   # real alerts pass
        p = read("screen_pass.c")
        self.assertIn("if (owner_guard_refuse(STEPS[i].cmd)) { aborted = true; break; }", p)
        self.assertIn("aborted = touched_since(t0) || owner_guard_refuse(STEPS[i].cmd);", p)
        i = p.index('if (!aborted) nav_show("chatexp 0");')
        self.assertNotIn('nav_show("home")', p[i:p.index("use_log(\"st aborted: the owner\")", i)])   # an abort shows nothing more
        self.assertIn('"owner_guard.c"', (FW / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
