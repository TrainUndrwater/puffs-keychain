"""Camera clips, faster (22 Dec real-use log: a median 2.8 fps, 126-162 ms a frame from the SD card, against ~20).

Card frames are read and decoded by a clip player task on core 1, so LVGL drawing the last frame (core 0) and the
watch worker's downloads no longer hold up the next one; the 565 packing goes four pixels a step; and one line a
clip says where the time went (fetch / decode / lock wait / shown fps)."""
import ctypes, pathlib, random, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def build():
    d = tempfile.mkdtemp()
    so = pathlib.Path(d) / "cpl.so"
    subprocess.run(["cc", "-O2", "-Wall", "-Werror", "-shared", "-fPIC", "-o", str(so), str(FW / "camplay_logic.c")], check=True)
    lib = ctypes.CDLL(str(so))
    lib.camplay_pack565.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
    lib.camplay_next_step.argtypes = [ctypes.c_bool] * 6 + [ctypes.c_longlong]
    lib.camplay_time_line.argtypes = [ctypes.c_char_p, ctypes.c_size_t] + [ctypes.c_int] * 6
    return lib


def fn(src, head):
    f = src[src.index(head):]
    return f[:f.index("\n}\n") + 3]


class Pack565(unittest.TestCase):
    def setUp(self):
        self.lib = build()

    def test_same_pixels_as_the_old_loop(self):
        rnd = random.Random(22)
        for n in list(range(0, 18)) + [464, 464 * 16, 352 * 8]:
            for off_in in (0, 1, 3):
                for off_out in (0, 1):   # word aligned, and not (the byte-by-byte way)
                    raw = bytes(rnd.randrange(256) for _ in range(n * 3))
                    src = ctypes.create_string_buffer(raw + b"\0" * 8, len(raw) + 8 + 4)
                    buf_in = ctypes.create_string_buffer(len(raw) + 16)
                    ctypes.memmove(ctypes.addressof(buf_in) + off_in, src, len(raw))
                    out = (ctypes.c_uint16 * (n + 4))(*([0xBEEF] * (n + 4)))
                    self.lib.camplay_pack565(ctypes.addressof(buf_in) + off_in, ctypes.addressof(out) + 2 * off_out, n)
                    want = [((raw[3*i] & 0xF8) << 8) | ((raw[3*i+1] & 0xFC) << 3) | (raw[3*i+2] >> 3) for i in range(n)]
                    got = list(out)[off_out:off_out + n]
                    self.assertEqual(got, want, (n, off_in, off_out))
                    self.assertEqual(out[off_out + n], 0xBEEF)   # never past the end

    def test_the_decoder_uses_it(self):
        play = (FW / "camplay.c").read_text()
        dl = fn(play, "static bool decode_locked(const uint8_t *in, int len, uint16_t *px, int side, int *got_side)\n{")
        self.assertIn("camplay_pack565(s_blk, px + at, n);", dl)
        self.assertIn("if ((size_t)n > total - at) n = (int)(total - at);", dl)   # never past the picture
        self.assertIn('"camplay_logic.c"', (FW / "CMakeLists.txt").read_text())


class PlayerNeverSpins(unittest.TestCase):
    def setUp(self):
        self.step = build().camplay_next_step

    def test_steps(self):
        s = self.step
        SLEEP = -1
        self.assertEqual(s(False, False, False, False, False, False, -50), SLEEP)   # no clip: asleep until poked
        self.assertEqual(s(True, True, False, False, False, False, -50), SLEEP)     # the worker's pass (the Mac)
        self.assertEqual(s(True, False, False, False, False, True, -50), SLEEP)     # waits for the download's poke
        self.assertEqual(s(True, False, False, False, False, False, -50), 0)        # due: at once, no 10 ms nap
        self.assertEqual(s(True, False, False, False, False, False, 0), 0)
        self.assertEqual(s(True, False, False, False, False, False, 30), 30)        # the 50 ms gap's rest
        self.assertEqual(s(True, False, False, False, False, False, 9000), 500)
        self.assertEqual(s(True, False, True, False, False, False, -50), 20)
        self.assertEqual(s(True, False, False, True, False, False, -50), 15)        # a 352 px frame waits for the main loop
        self.assertEqual(s(True, False, False, False, True, False, -50), 200)       # an ask has the Wi-Fi

    def test_zero_only_when_a_frame_is_due(self):
        import itertools
        for on, worker, held, ready, talk, behind in itertools.product([False, True], repeat=6):
            for due in (-100, 0, 1, 49, 600):
                ms = self.step(on, worker, held, ready, talk, behind, due)
                if ms == 0:
                    self.assertTrue(on and not worker and not held and not ready and not talk and not behind and due <= 0)
                self.assertLessEqual(ms, 500)


class JpegBuffer(unittest.TestCase):
    def test_cap(self):
        cap = build().camplay_jpg_cap
        M = 128 * 1024
        self.assertEqual(cap(20000, M), 48 * 1024)    # one size covers a clip's frames, as a rule
        self.assertEqual(cap(50000, M), 64 * 1024)
        self.assertEqual(cap(65536, M), 64 * 1024)
        self.assertEqual(cap(M, M), M)
        self.assertEqual(cap(M + 1, M), 0)
        self.assertEqual(cap(0, M), 0)


class ClipTimeLine(unittest.TestCase):
    def line(self, *a):
        lib = build()
        b = ctypes.create_string_buffer(200)
        n = lib.camplay_time_line(b, 200, *a)
        self.assertEqual(n, len(b.value))
        return b.value.decode()

    def test_says_where_the_time_went(self):
        t = self.line(50, 50 * 21, 50 * 58, 50 * 3, 50, 4900)
        self.assertEqual(t, "camera clip time: 50 frames, each fetch 21 ms, decode 58, lock wait 3; 10.0 fps shown")

    def test_short_whatever_the_numbers(self):
        for a in [(9999, 2**31 - 1, 2**31 - 1, 2**31 - 1, 99999, 1), (0, 0, 0, 0, 0, 0), (-5, -9, -9, -9, -1, -1)]:
            self.assertLess(len(self.line(*a)), 112, a)

    def test_logged_each_clip(self):
        play = (FW / "camplay.c").read_text()
        cl = fn(play, "static void clip_log(void)")
        self.assertIn('", replay %.1f fps"', cl)        # the harness reads it (30 Dec)
        self.assertIn("if (s.again && ++s.re_n == 2) s.re_at = s.last_at;", play)
        self.assertIn("camplay_time_line(line, sizeof(line), s.t_n, s.t_fetch, s.t_dec, s.t_lock, s.shown, ms);", cl)
        self.assertIn('use_log("%s; %u read ahead", line, s_pf_hits);', cl)
        fd = fn(play, "static void frame_done(")
        self.assertIn("s.t_n++; s.t_fetch += took - dec; s.t_dec += dec;", fd)
        tk = fn(play, "void camplay_tick(void)")
        self.assertLess(tk.index("int64_t t = now_ms();"), tk.index("bsp_display_lock(-1);"))
        self.assertIn("s.t_lock += (int)(now_ms() - t);", tk)
        st = fn(play, "void camplay_start(")
        self.assertIn("s.t_n = s.t_fetch = s.t_dec = 0;", st)
        self.assertIn("s.t_lock = 0;", st)


class ClipPlayerOnCoreOne(unittest.TestCase):
    def setUp(self):
        self.play = (FW / "camplay.c").read_text()

    def test_task_in_psram_on_core_one(self):
        st = fn(self.play, "void camplay_start(")
        m = re.search(r'xTaskCreatePinnedToCoreWithCaps\(player_task, "camplay", (\d+), NULL, (\d), &s_player, 1, MALLOC_CAP_SPIRAM\)', st)
        self.assertTrue(m)
        self.assertLessEqual(int(m.group(1)), 8192)
        self.assertLessEqual(int(m.group(2)), 3)   # under the pal's sprites (4) on that core
        self.assertIn("s_player = NULL;   // the worker plays it all, as before", st)
        self.assertLess(st.index("s.worker = false;"), st.index("poke_player();"))

    def test_poked_when_frames_land_or_the_clip_ends(self):
        self.assertIn("poke_player();", fn(self.play, "static void coming(const char *id, int have)"))
        self.assertIn("poke_player();", fn(self.play, "static void release(bool put_back)"))
        fd = fn(self.play, "static void frame_done(")
        self.assertIn("if (round) poke_player();", fd)
        self.assertEqual(fd.count("s.worker = false;"), 2)   # each time round the card first again

    def test_worker_keeps_the_mac_and_the_still(self):
        f = fn(self.play, "void camplay_fetch(void)")
        self.assertIn("bool mine = s.worker || s.raw || s.still || !s_player;", f)
        self.assertIn("if (!mine || !s.on", f)
        self.assertIn('"/camera/frame?id=%s&i=%d&f=jpg"', f)   # the Mac, as before
        self.assertIn("s_retry < 5", f)

    def test_player_reads_the_card_and_hands_back(self):
        p = fn(self.play, "static int player_step(void)")
        self.assertIn("int n = idx ? 0 : player_read(id, i, gen);", p)   # (a drawing's own frames aren't JPEGs: test_clip8.py)
        self.assertIn("decode_ms(s_pj, n, px, side, &fside, &dec, gen)", p)
        self.assertIn("if (!stale) s.worker = true;", p)        # not on the card: the worker asks the Mac
        self.assertIn("if (s_wake) s_wake();", p)
        self.assertIn("behind && s.next >= s_have", p)           # behind the download, never ahead of it
        self.assertIn("talk_hushed() && camplay_cached(id)", p)  # an ask holds it, as on the worker
        self.assertIn("bigbuf_put(s_pj); s_pj = NULL;", p)   # its JPEG buffer goes with the clip
        self.assertNotIn("watch_request", p)                     # no Wi-Fi from core 1
        r = fn(self.play, "static int file_read(const char *id, int i, uint8_t **buf, int *cap_io)")
        self.assertIn("camplay_jpg_cap(len, JPG_MAX)", r)
        self.assertIn("MALLOC_CAP_SPIRAM", r)

    def test_next_frame_read_while_this_one_decodes(self):
        # 24 Dec (after-christmas): real use 21-23 Dec, each frame's card read (50-60 ms) then its decode (~105 ms)
        # one after the other, 6.1 fps at best; the reader (core 0) reads frame i+1 while frame i decodes
        r = fn(self.play, "static int player_read(const char *id, int i, int gen)")
        self.assertIn("if (n > 4 && camplay_ahead_ask(&ahead)) pf_ask(id, i + 1);", r)
        self.assertIn("got = n > 4;   // not there yet when it was read (its clip still coming): read again now", r)
        self.assertIn("else n = file_read(id, i, &s_pj, &s_pj_cap);", r)
        self.assertIn('xTaskCreatePinnedToCoreWithCaps(pf_task, "camread", 4096, NULL, 2, &s_pf_th, 0, MALLOC_CAP_SPIRAM)', self.play)
        self.assertIn("pf_free(); clip8_read_free(); }", fn(self.play, "static int player_step(void)"))
        self.assertIn('use_log("%s; %u read ahead", line, s_pf_hits);', self.play)
        t = fn(self.play, "static void player_task(void *arg)\n{")
        self.assertIn("if (ms == 0) continue;", t)
        self.assertIn("ulTaskNotifyTake(pdTRUE, t ? t : 1);", t)   # never a 0-tick wait (a spin)

    def test_downloads_no_longer_wait_on_a_decode(self):
        # the worker's camplay_fetch between two downloads now returns at once for card frames
        c = fn(self.play, "static void cache_clip(const char *id)\n{")
        self.assertIn("if (on) camplay_fetch();", c)
        self.assertIn("coming(id, i + 1);", c)


class ClipStartsWhenPsramIsInPieces(unittest.TestCase):
    """22 Dec 11:54 AM, after a call: "camera clip: 5 tries in 5378 ms, never started (card yes, worker: waiting ...,
    PSRAM largest 288 KB)". The still held the clip's first 464 px buffer; the second (430 KB) never fit, so every
    try a second apart returned without a clip or a log line. Now one more try, then the still's buffer alone."""

    def setUp(self):
        self.play = (FW / "camplay.c").read_text()
        self.lib = build()
        self.lib.camplay_pair_gives_up.argtypes = [ctypes.c_int]
        self.lib.camplay_pair_gives_up.restype = ctypes.c_bool

    def tries_until_it_plays(self, retry_ms):
        # cam_alert_tick's retry loop against the real rule: the pair never fits (largest block 288 KB < 430 KB)
        waited = 0
        for n in range(1, 7):
            if self.lib.camplay_pair_gives_up(waited):
                return n, waited
            waited += retry_ms
        return None, waited

    def test_plays_by_the_second_try(self):
        cam = (FW / "cam_alert.c").read_text()
        m = re.search(r"s_clip_tries\+\+ < (\d+)\) \{ s_clip_wait = true; s_clip_retry_at = now_ms\(\) \+ (\d+); \}", cam)
        self.assertTrue(m)
        n, waited = self.tries_until_it_plays(int(m.group(2)))
        self.assertEqual(n, 2)                   # was: never, in 5 tries
        self.assertLessEqual(waited, 1100)       # on the glass about a second after the first try
        self.assertLessEqual(n, int(m.group(1)))
        self.assertFalse(self.lib.camplay_pair_gives_up(0))   # the first try still waits for the pal's frames to go

    def test_the_stills_buffer_plays_it_and_says_so(self):
        st = fn(self.play, "void camplay_start(")
        gate = st[st.index("if (!camplay_pair_gives_up(waited) && "):]
        self.assertLess(gate.index("return;"), gate.index("a = b; b = NULL;"))
        self.assertIn('use_log("camera clip: one buffer, no room for its pair in %d ms (PSRAM largest %u KB)"', st)
        self.assertLess(st.index("a = b; b = NULL;"), st.index("if (a && !b && size == CAMPLAY_FULL) {"))   # the one-buffer path
        self.assertIn("s_pair_id[0] = 0;", st)
        self.assertIn("now_ms() - s_pair_since > 5000", st)   # a clip opened again later waits afresh

    def test_no_silent_fallbacks(self):
        # the player's JPEG buffer (48-64 KB as a rule) fits a 112-288 KB block; short of it, the worker tries, and
        # with no first frame at all the still stays with one line saying why
        self.assertIn("if (n < 0) use_log(\"camera clip: no room for the player's JPEG", fn(self.play, "static int player_step(void)"))
        fd = fn(self.play, "static void frame_done(")
        self.assertIn('use_log("camera clip: no first frame, the still stays (%s, PSRAM largest %u KB)"', fd)
        cap = build().camplay_jpg_cap
        self.assertLessEqual(cap(60000, 128 * 1024), 112 * 1024)


if __name__ == "__main__":
    unittest.main()
