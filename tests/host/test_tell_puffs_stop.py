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
                ("most", ctypes.c_uint32), ("lost", ctypes.c_uint32), ("floor_db", ctypes.c_float), ("heard", ctypes.c_bool)]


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
        c.live_stop_sends.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint]
        c.live_send_done.argtypes = [ctypes.c_longlong, ctypes.c_uint, ctypes.c_uint, ctypes.c_bool, ctypes.c_longlong, ctypes.c_bool]
        c.owner_guard_logic.argtypes = [ctypes.c_int64] * 3
        c.live_stop_waits.restype = c.live_send_over.restype = ctypes.c_bool
        c.live_stop_waits.argtypes = [ctypes.c_bool, ctypes.c_bool]
        c.live_send_over.argtypes = [ctypes.c_longlong]
        c.live_early.restype = ctypes.c_size_t
        c.live_early.argtypes = [ctypes.POINTER(Early), ctypes.POINTER(ctypes.c_int16), ctypes.c_size_t, ctypes.c_bool,
                                 ctypes.POINTER(ctypes.c_int16)]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def sends(self, speaking=False, sending=False, utt=0, yt=0, pt=0):
        return self.c.live_stop_sends(speaking, sending, utt, yt, pt)

    def test_stop_sends_your_unanswered_words(self):
        self.assertTrue(self.sends(utt=1))                 # before the line is up: you spoke, nothing came back yet
        self.assertTrue(self.sends(utt=1, yt=1))           # just after up / mid-sentence: heard, not yet answered
        self.assertTrue(self.sends(utt=2, yt=1, pt=1))     # a second thing said after a reply

    def test_stop_while_puffs_looks_it_up_waits_for_the_answer(self):
        # "one sec", then Stop: the call hung up while a Tell Puffs note was still being made, so the confirmation
        # never came and the note lost its why. A lookup under way is waited for, even after Puffs has answered.
        self.assertTrue(self.c.live_stop_waits(False, True))
        self.assertFalse(self.c.live_stop_waits(True, True))     # a second Stop hangs up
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
        self.assertLess(tick.index("LIVE_LOOKING"), tick.index("live_send_done("))
        self.assertIn('live_send_over(now_ms() - s_send_first)', tick)

    def test_stop_hangs_up_otherwise(self):
        self.assertFalse(self.sends())                     # nothing said
        self.assertFalse(self.sends(utt=1, yt=1, pt=1))    # after a reply: answered
        self.assertFalse(self.sends(speaking=True, utt=1)) # Puffs talking: the press hangs up as now
        self.assertFalse(self.sends(sending=True, utt=1))  # a second Stop: at once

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


class Wiring(unittest.TestCase):
    def test_sending_goes_when_the_answer_comes_or_the_call_ends(self):
        c = read("live_chat.c")
        self.assertIn("if (live_speaking()) { if (!s_spoke_at) nav_chat_sending(false); s_spoke_at = now_ms(); }", c)
        self.assertIn("if (s_sending) nav_chat_sending(false);", c)
        n = read("nav.c")
        self.assertIn('nav_chat_live_line_locked("Sending...");', n)
        self.assertIn("lv_obj_add_event_cb(s_sending_row, sending_gone_cb, LV_EVENT_DELETE, NULL);", n)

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

    def test_the_stop_square_and_a_second_press_go_through_live_chat_stop(self):
        v = read("voicechat.c")
        self.assertIn('if (live_chat_stop("the stop square")) return;', v)
        c = read("live_chat.c")
        self.assertIn('else live_chat_stop("a second press");', c)
        self.assertIn("live_finish()", c)
        self.assertIn("nav_chat_sending(true);", c)
        self.assertNotIn("…", c[c.index("bool live_chat_stop("):c.index("void live_chat_again(void)")])

    def test_the_mic_goes_quiet_but_what_was_kept_still_goes(self):
        s = read("live.c")
        self.assertIn("live_early(&s_early, q ? hush : x, n,", s)
        self.assertIn("atomic_store(&s_mic_quiet, false);", s)   # each call starts listening

    def test_a_call_with_your_voice_and_no_words_says_so(self):
        c = read("live_chat.c")
        self.assertIn("That didn't get saved. Try again?", c)
        self.assertIn('use_log("tell puffs: from %s, spoke %u, heard %u, shown %u, answered %u, stop %s%s, unsent at stop %d ms"', c)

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
