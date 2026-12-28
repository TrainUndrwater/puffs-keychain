"""in a call, a question heard but not written down. As your voice ends with no words yet,
your turn folds out of the strip as a voice message (the original fold, 81e33c1f); its words turn it into text in the
same row; LIVE_WAVE_MISSED_MS with none: GPT asks you to say it again in its own words (once since your last words,
never over a reply, after an answer, or while a lookup works); line down: one built-in line."""
import ctypes, json, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class Wave(ctypes.Structure):
    _fields_ = [("st", ctypes.c_int), ("at", ctypes.c_longlong), ("utt", ctypes.c_uint)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "ll.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(so), str(FW / "live_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.live_wave_step.argtypes = [ctypes.POINTER(Wave), ctypes.c_longlong, ctypes.c_bool, ctypes.c_int, ctypes.c_int, ctypes.c_uint]
        cls.L.live_repeat_due.restype = ctypes.c_bool

    def step(self, w, now, words=False, v=0, q=0, u=0):
        return self.L.live_wave_step(ctypes.byref(w), now, words, v, q, u)

    def test_voice_ends_no_words_shows(self):
        w = Wave()
        self.assertEqual(self.step(w, 0, v=300, q=400, u=1), 0)    # under 0.5 s voiced: noise, nothing
        self.assertEqual(self.step(w, 0, v=600, q=200, u=1), 0)    # still talking
        self.assertEqual(self.step(w, 100, v=600, q=400, u=1), 1)  # voice ended: the voice message
        self.assertEqual(self.step(w, 200, v=600, q=600, u=1), 0)  # once per utterance

    def test_words_first_no_fold(self):
        w = Wave()
        self.assertEqual(self.step(w, 0, words=True, v=600, q=400, u=1), 0)
        self.assertEqual(self.step(w, 50, words=True, v=600, q=600, u=1), 0)

    def test_missed_after_8s_and_again_same_bubble(self):
        w = Wave()
        self.step(w, 1000, v=600, q=400, u=1)
        self.assertEqual(self.step(w, 8999, v=600, q=8000, u=1), 0)
        self.assertEqual(self.step(w, 9000, v=600, q=8000, u=1), 2)
        self.assertEqual(self.step(w, 9500, v=0, q=0, u=1), 0)      # missed once
        self.assertEqual(self.step(w, 12000, v=700, q=400, u=2), 1)  # you speak again: shown again (nav keeps the row)

    def test_hang_up_still_times_out(self):
        w = Wave()
        self.step(w, 0, v=600, q=400, u=3)
        self.assertEqual(self.step(w, 8000, u=3), 2)   # the call is over: no voice, the clock still runs

    def test_late_words_clear(self):
        w = Wave()
        self.step(w, 0, v=600, q=400, u=1)
        self.assertEqual(self.step(w, 5000, words=True, u=1), 0)
        self.assertEqual(self.step(w, 20000, u=1), 0)   # never missed

    def test_repeat_due_rules(self):
        f = self.L.live_repeat_due
        self.assertTrue(f(False, False, False, False))
        self.assertFalse(f(True, False, False, False))    # a reply is running
        self.assertFalse(f(False, True, False, False))    # the turn was answered
        self.assertFalse(f(False, False, True, False))    # a lookup or drawing works on it
        self.assertFalse(f(False, False, False, True))    # asked once since your last words

    def test_no_instructions_append_for_it(self):   # GPT-Live won't speak from one, and it can leak into the next turn
        for f in ("live.c", "live_logic.h", "live_chat.c"):
            self.assertNotIn("repeat_ask", read(f))
            self.assertNotIn("LIVE_REPEAT_ASK", read(f))


class Wired(unittest.TestCase):
    def test_chat(self):
        c = read("live_chat.c")
        w = body(c, "static void wave_tick(void)")
        self.assertNotIn("nav_chat_live_wave();", w)          # no bubble from sound alone: it comes with its words
        self.assertIn("s_wave_due = true;", w)
        self.assertIn("if (s_wave_due && !on_home) { s_wave_due = false; if (nav_chat_live_turn_none()) nav_chat_live_wave(); }", c)
        self.assertIn("live_repeat_due(live_speaking(), s_answered, live_state() == LIVE_LOOKING, s_asked)", w)
        self.assertIn("again_start(!audio_incognito())", w)                   # words alone in Silent
        self.assertIn("nav_chat_live_line(LIVE_LOST_LINE);", w)   # the line down: one line, no bubble
        t = body(c, "void live_chat_tick(void)")
        self.assertLess(t.index("wave_tick();"), t.index("if (!s_on) return;"))   # runs on after a hang-up
        self.assertIn("s_turn_words = true; s_asked = false; s_again_off = true;", c)

    def test_say_again_line(self):
        c, l, v = read("live_chat.c"), read("live.c"), read("voices.c")
        t = body(c, "static void again_task(void *arg)")
        self.assertIn('snprintf(skip, sizeof(skip), "%d,%d", s_again_last[0], s_again_last[1]);', t)   # never the last two
        self.assertIn("voices_again_fetch(skip, !sound, words, sizeof(words), &num, &pcm)", t)
        self.assertIn("LIVE_AGAIN_TEXT", t)                                    # the voice has none: words only
        self.assertLess(t.index("nav_chat_live_say(words);"), t.index("live_again_play(pcm, n, words)"))   # shown as said
        self.assertIn("if (s_again_off) live_again_stop();", t)               # your words came: it stops
        self.assertIn("heap_caps_free(pcm);", t)
        sp = body(l, "static void speaker_task(void *arg)")
        self.assertIn("atomic_store(&s_again_n, 0);   // GPT speaks: its words, not the line", sp)   # one producer only
        self.assertIn("memcpy(out, s_again_pcm + pos, (size_t)k * 2);", sp)   # through the call's own speaker
        self.assertLess(sp.index("memcpy(out, s_again_pcm"), sp.index("if (s_spk_db > -55) atomic_store(&s_loud_at"))   # live_speaking(): the mic ignores it
        self.assertIn("atomic_store(&s_again_n, 0);       // a line left half-said", sp)
        self.assertIn("session.thinking.append", body(l, "bool live_again_play(const int16_t *pcm, int n, const char *words)"))
        f = body(v, "int voices_again_fetch(")
        self.assertIn('"/live/again?voice=%s&skip=%s%s"', f)
        self.assertIn("memmove(buf, nl + 1, bytes);", f)

    def test_screen_pass_hooks(self):
        n = read("nav.c")
        for h in ('"livewave"', '"livewords:"', '"liveclear"'):
            self.assertIn(h, n)

    def test_nav_same_row(self):
        n = read("nav.c")
        wv = body(n, "void nav_chat_live_wave(void)")
        self.assertIn("voicechat_wave_bubble(lv_obj_get_parent(s_you))", wv)
        self.assertIn("voicechat_wave_fold();", wv)
        self.assertIn("if (s_wave_you && lv_obj_is_valid(s_wave_you)) {   // the same turn again", wv)
        self.assertIn("if (waved) voicechat_words_in(s_you);", body(n, "static void you_set(const char *text)"))
        self.assertIn("a late transcript: its own row", body(n, "void nav_chat_live_you(const char *all, bool faint)"))

    def test_fold_is_the_original(self):
        v = read("voicechat.c")
        ff = body(v, "static void fold_frame(float e)")
        self.assertIn("vc_fold_at(e, s_bx, s_by, &f);", ff)
        self.assertIn("vc_capsule(pic_rgb(p), pic_a(p), (int)W, (int)H, W / 2 - half, H / 2, W / 2 + half, H / 2, r, c565(VC_BLUE), f.box_a);", ff)
        self.assertIn("#define VC_SEND_MS   UI_MOTION_FOLD_MS", v)
        self.assertIn("#define VC_WORDS_MS  450", v)
        self.assertIn("else fold_frame(vc_ease(t));", body(v, "static void fold_tick(int64_t now)\n{"))
        fo = body(v, "bool voicechat_wave_fold(void)")
        self.assertIn("!nav_chat_open()", fo)                                     # Messages not showing: no motion
        self.assertIn("pic_alloc(&s_fold_pic, VC_FOLD_IMG_W, VC_FOLD_IMG_H, true)", fo)   # first use; no memory: no motion
        self.assertIn("&& !s_folding) strip_step(now, ", v)                     # the strip holds still meanwhile
        self.assertIn("heap_caps_free(s_fold_pic.buf);", body(v, "static void fold_tick(int64_t now)\n{"))   # given back after

    def test_mic_utterance_not_puffs(self):
        l = read("live.c")
        self.assertIn("if (voiced && !live_speaking()) {", body(l, "static void utt_feed(bool voiced, int ms)"))
        self.assertIn("utt_feed(!q && s_early.quiet == 0, (int)(n / 16));", l)


class ScreenPass(unittest.TestCase):
    def test_hooks_for_screenshots(self):
        self.assertIn('char what[160] = "";', read("sync.c"))   # a 4-line prompt fits "drawgif:<prompt>"
        n = read("nav.c")
        i = n.index('if (!strcmp(what, "livewave")) {')
        self.assertLess(n.index("voicechat_wave_sample(true);", i), n.index("nav_chat_live_wave();", i))
        self.assertIn("if (s_wave_sample)", read("voicechat.c"))
        sp = read("screen_pass.c")
        self.assertEqual(sp.count('{ "m3000:camplayer", 9000 },\n    { "m1500:stroke 233 460 233 60 260", 2200 },'), 2)
