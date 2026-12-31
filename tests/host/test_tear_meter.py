"""The tear meter (27 Dec, a counters-only build): every frame on every screen judged against the panel's scan on its
real numbers (rows, first strip sent, frame done, last TE pulse) with te_pace_safe_p, summed per movement into a
"tear: <name> ..." line after ui_meas's fps line. The verdict's arithmetic, the wiring in board.c (measurement only:
it never holds a strip) and a begin/end for every movement the pass covers."""
import ctypes, pathlib, re, subprocess, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"


def read(name):
    return (FW / name).read_text()


DRIVER = r'''
#include "tear_meter_logic.h"
int risk(unsigned ph, int d, int y0, int y1, int period) { return tear_frame_risk(ph, d, y0, y1, period); }
int safe(int ph, int d, int y0, int y1, int period) { return te_pace_safe_p(ph, d, y0, y1, 466, TE_PACE_MARGIN, period); }
static tear_sum_t s;
void reset(void) { s = (tear_sum_t){ 0 }; }
void add(int rows, int d, int r, int w) { tear_sum_add(&s, rows, d, r, w); }
unsigned frames(void) { return s.frames; }
unsigned judged(void) { return s.judged; }
int risk_pct(void) { return tear_pct(s.risk, s.judged); }
int waited_pct(void) { return tear_pct(s.waited, s.frames); }
int us_row(void) { return tear_us_row(&s); }
int rows(void) { return tear_rows(&s); }
int pct(unsigned k, unsigned n) { return tear_pct(k, n); }
'''


class Verdict(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(DRIVER)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-w", f"-I{FW}", "-o", str(d / "t.so"), str(d / "t.c")], check=True)
        cls.L = ctypes.CDLL(str(d / "t.so"))

    def test_no_pulse_or_nothing_sent_is_not_judged(self):
        self.assertEqual(self.L.risk(60000, 5000, 0, 465, 16667), -1)   # no TE pulse for 60 ms
        self.assertEqual(self.L.risk(70000, 5000, 0, 465, 16667), -1)
        self.assertEqual(self.L.risk(1000, 0, 0, 465, 16667), -1)       # no time
        self.assertEqual(self.L.risk(1000, 5000, 10, 9, 16667), -1)     # no rows

    def test_it_is_te_pace_safe_on_the_real_numbers(self):
        for ph in range(0, 59000, 700):
            for d in (2000, 9000, 16000, 26000, 40000):
                for y0, y1 in ((0, 465), (86, 465), (200, 260), (0, 120)):
                    want = 0 if self.L.safe(ph % 16667, d, y0, y1, 16667) else 1
                    self.assertEqual(self.L.risk(ph, d, y0, y1, 16667), want, (ph, d, y0, y1))

    def test_safe_and_at_risk_frames(self):
        # the whole glass in 8 ms (twice the scan's pace): sent 10 ms after the pulse it runs below the scan's row 280,
        # and the next pass starts behind it; sent 3 ms after, it catches the scan (row 84) within ~3 ms
        self.assertEqual(self.L.risk(10000, 8000, 0, 465, 16667), 0)
        self.assertEqual(self.L.risk(3000, 8000, 0, 465, 16667), 1)
        # the whole glass at the scan's own pace, started with it: the two lines run together (inside the margin)
        self.assertEqual(self.L.risk(0, 16667, 0, 465, 16667), 1)
        # 55 us a row (25.6 ms): slower than the scan, safe only when started just behind it (the scan laps it later);
        # Messages' 88 us a row (41 ms, ~2.5 passes): the scan laps it whenever it starts
        self.assertEqual(self.L.risk(2000, 466 * 55, 0, 465, 16667), 0)
        self.assertEqual(self.L.risk(8000, 466 * 55, 0, 465, 16667), 1)
        for ph in range(0, 16667, 500):
            self.assertEqual(self.L.risk(ph, 466 * 88, 0, 465, 16667), 1, ph)

    def test_the_phase_wraps_by_the_learned_period(self):
        self.assertEqual(self.L.risk(3000 + 16000, 8000, 0, 465, 16000), self.L.risk(3000, 8000, 0, 465, 16000))

    def test_sums(self):
        self.L.reset()
        self.L.add(466, 466 * 60, 1, 0)
        self.L.add(100, 100 * 40, 0, 1)
        self.L.add(466, 9000, -1, 1)   # not judged: counted, waited, but not in at-risk or us/row
        self.L.add(200, 200 * 50, 0, 0)
        self.assertEqual(self.L.frames(), 4)
        self.assertEqual(self.L.judged(), 3)
        self.assertEqual(self.L.risk_pct(), 33)
        self.assertEqual(self.L.waited_pct(), 50)
        self.assertEqual(self.L.us_row(), (466 * 60 + 100 * 40 + 200 * 50) // (466 + 100 + 200))
        self.assertEqual(self.L.rows(), round((466 + 100 + 200) / 3))   # the judged frames' only
        self.L.reset()
        self.assertEqual(self.L.rows(), 0)
        self.assertEqual(self.L.pct(0, 0), 0)
        self.assertEqual(self.L.pct(2, 3), 67)


class BoardWiring(unittest.TestCase):
    B = read("board.c")

    def block(self):
        b = self.B
        a = b.index("// The tear meter (27 Dec")
        return b[a:b.index("\n}\n", b.index("static void tm_start(", a))]

    def test_hooks_and_kconfig(self):
        t = self.block()
        for ev in ("LV_EVENT_REFR_START", "LV_EVENT_FLUSH_START", "LV_EVENT_REFR_READY"):
            self.assertIn(f"lv_display_add_event_cb(d, tm_frame_cb, {ev}, NULL);", t)
        self.assertIn("tear_frame_risk(s_tm_phase, d_us, s_tm_y0, s_tm_y1, s_tm_period)", t)
        self.assertIn("ui_meas_tear_frame(rows, d_us, risk, s_tm_waited);", t)
        self.assertIn("s_tm_waited = board_te_refr_hold_us() > 0;", t)
        self.assertIn("config PUFFS_TEAR_METER", read("Kconfig.projbuild"))
        self.assertIn("#if defined(CONFIG_PUFFS_TEAR_METER) && CONFIG_PUFFS_TEAR_METER", self.B)

    def test_measurement_only(self):
        t = self.block()
        for never in ("te_hold(", "vTaskDelay", "esp_rom_delay_us", "te_pace_wait_us", "lv_display_flush_ready"):
            self.assertNotIn(never, t)

    def test_after_the_te_hold_so_its_hold_is_known(self):
        b = self.B
        w = b.index("        te_wait_start(d);")
        self.assertLess(w, b.index("        tm_start(d);"))


class TearLine(unittest.TestCase):
    def test_line(self):
        m = read("ui_meas.c")
        self.assertIn('"tear: %s%s%s %u frames, %.1f fps, %d%% at risk, %d%% waited, us/row %d, rows %d"', m)
        self.assertIn("s_tear = (tear_sum_t){ 0 };", m)   # each begin starts afresh
        self.assertIn("if (s_name) tear_sum_add(&s_tear, rows, d_us, risk, waited);", m)

    def test_idle_measurement_never_blocks_another(self):
        m = read("ui_meas.c")
        self.assertIn("bool ui_meas_busy(void) { return s_name != NULL && !s_idle; }", m)
        b = m[m.index("void ui_meas_begin(const char *name)"):]
        self.assertIn("s_idle = false;", b[:b.index("\n}\n")])

    # every movement the pass and real use cover has its begin and end
    MOVES = {
        "nav.c": ["settings scroll", "messages scroll", "drawer scroll", "drawer sheet", "messages sheet", "panel slide",
                  "pals glide", "pals change", "messages chatscroll"],
        "haptic_lab.c": ["haptics scroll"],
        "vnotes_app.c": ["notes list scroll", "notes player scroll", "notes slide"],
        "speaker_tiles.c": ["speakers scroll", "speakers sheet"],
        "music.c": ["music recent scroll", "music volume scroll", "music page", "music volume page",
                    "music art"],
        "gallery.c": ["gallery scroll", "gallery grow", "gallery page", "gallery drag", "gallery shrink", "gallery close"],
        "watch.c": ["now pull", "alerts card drag", "alerts scroll"],
        "home_watch.c": ["watch stack"],
        "voicechat.c": ["talk bar", "talk bar fold"],
        "camplay.c": ["camera clip"],
        "cam_alert.c": ["camera player"],
        "sprites.c": ["face loop", "faces preview"],
        "ui_motion.c": ["messages glide"],
    }

    def test_every_movement(self):
        for f, names in self.MOVES.items():
            src = read(f)
            for n in names:
                q = re.escape(f'"{n}"')
                if re.search(r"ui_meas_(?:scroll\([^,;]+, |for\(|track\([^,;]+,[^,;]+, )" + q, src):
                    continue   # ends by itself: SCROLL_END, its timer, the state turning false
                self.assertRegex(src, r"ui_meas_begin(?:_idle)?\(" + q, (f, n))
                self.assertRegex(src, r"ui_meas_end(?:_as)?\(" + q, (f, n))

    def test_face_loop_only_in_the_meter_build(self):
        s = read("sprites.c")
        i = s.index('ui_meas_begin_idle("face loop")')
        self.assertIn("#if defined(CONFIG_PUFFS_TEAR_METER) && CONFIG_PUFFS_TEAR_METER", s[i - 1100:i])

    def test_face_loop_asks_for_the_bar_not_the_style(self):
        # 28 Dec: gated by !voicechat_on(), always true since Classic went: 0 "face loop" lines in the log, ever
        self.assertIn("s_on = true;", read("voicechat.c")[read("voicechat.c").index("void voicechat_init(void)"):])
        s = read("sprites.c")
        i = s.index('ui_meas_begin_idle("face loop")')
        gate = s[s.rindex("if (cur == SPR_IDLE", 0, i):i]
        self.assertIn("!voicechat_moving()", gate)
        self.assertNotIn("voicechat_on()", gate)
        self.assertIn("60000000LL", gate)   # one loop a minute: the log isn't flooded

    def test_idle_measurement_ends_or_is_dropped(self):
        m = read("ui_meas.c")
        self.assertIn("void ui_meas_drop_idle(void) { if (s_idle) { s_name = NULL; s_looks = s_idle = false; } }", m)
        s = read("sprites.c")
        self.assertEqual(s.count("ui_meas_drop_idle();"), 2)   # home's row begun afresh; the preview stopped or changed
        self.assertIn("if (frame == 0) ui_meas_drop_idle();", s)
        for n in ("face loop", "faces preview"):
            for k in range(s.count(f'"{n}"')):
                i = -1
                for _ in range(k + 1):
                    i = s.index(f'"{n}"', i + 1)
                self.assertGreater(s.rfind("#if defined(CONFIG_PUFFS_TEAR_METER)", 0, i), s.rfind("#endif", 0, i), n)

    def test_a_commanded_glide_is_measured_as_a_fingers(self):
        n = read("nav.c")
        b = n[n.index('"palswipe 1"'):]
        self.assertLess(b.index('ui_meas_begin("pals glide");'), b.index("pal_glide(0);"))


class Pass(unittest.TestCase):
    SH = ROOT / "tools" / "tear_pass.sh"

    def run_pass(self, fail_at=None, rc=0):
        """The pass with a sender that only notes what it's sent (nothing leaves this Mac), no real waits."""
        d = pathlib.Path(tempfile.mkdtemp())
        sent = d / "sent"
        (d / "send").write_text(f'#!/bin/bash\necho "$1" >> {sent}\n[ "$1" = "{fail_at}" ] && exit {rc}\nexit 0\n')
        (d / "sleep").write_text("#!/bin/bash\n")
        for f in ("send", "sleep"):
            (d / f).chmod(0o755)
        r = subprocess.run(["bash", str(self.SH), "--rounds", "1"], capture_output=True, text=True,
                           env={"PATH": f"{d}:/usr/bin:/bin", "HOME": str(d), "SHOW": str(d / "send"), "NO_LOG_WAIT": "1", "NOW_HM": "1200"})
        return r, sent.read_text().splitlines()

    def test_covers_the_screens(self):
        r, sent = self.run_pass()
        self.assertEqual(r.returncode, 0, r.stderr)
        for c in ("apps", "settings", "chat", "chatscroll", "chatcard", "stroke 10 8 10 420 320", "gallery", "gallery open",
                  "stroke 380 233 90 233 220", "pals", "palswipe 1", "palswipe -1", "notes", "camplayer"):
            self.assertIn(c, sent)

    def test_nothing_that_saves_sounds_or_records(self):
        _, sent = self.run_pass()
        for c in sent:
            self.assertFalse(c.startswith(("music", "palpick", "haptics", "talk", "alertseed", "loud", "quiet", "fpsswipe")), c)
        for k, c in enumerate(sent):   # on Voice notes only the pull from the top band: never its record button
            if c == "notes":
                self.assertEqual(sent[k + 1], "stroke 10 40 10 430 300")
                self.assertEqual(sent[k + 2], "home")
        self.assertEqual(sent.count("palswipe 1"), sent.count("palswipe -1"))

    def test_stops_for_good_at_the_owner(self):
        for rc, out in ((3, 3), (4, 4), (6, 6), (1, 4)):   # 1: the sender crashed
            r, sent = self.run_pass("chat", rc)
            self.assertEqual(r.returncode, out)
            self.assertEqual(sent[-1], "chat")   # nothing after it, not even home

    def test_a_refused_screen_stops_it_and_an_empty_one_is_skipped(self):
        r, sent = self.run_pass("settings", 5)
        self.assertEqual((r.returncode, sent[-1]), (1, "settings"))
        r, sent = self.run_pass("gallery open", 5)
        self.assertEqual(r.returncode, 0)
        self.assertNotIn("stroke 380 233 90 233 220", sent)
        self.assertEqual(sent[sent.index("gallery open") + 1], "stroke 10 40 10 430 300")

    def test_sender_tells_the_owner_from_a_refusal(self):
        import importlib.util
        sp = importlib.util.spec_from_file_location("show_one", ROOT / "tools" / "show_one.py")
        m = importlib.util.module_from_spec(sp)
        sp.loader.exec_module(m)
        self.assertEqual([m.code_for(s) for s in (200, 403, 401, 400, 500)], [0, 3, 3, 5, 4])
        self.assertIn('httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "the owner is using Puffs")', read("sync.c"))

    def test_real_sender_stops_the_pass(self):
        """tools/show_one.py itself against a fake Puffs on this Mac: a 403 at one step, or no answer, ends the pass."""
        import http.server, threading
        for how, code in (("403", 3), ("drop", 4), ("garbage", 4), ("500", 4)):
            seen = []

            class Fake(http.server.BaseHTTPRequestHandler):
                def do_POST(h):
                    what = h.rfile.read(int(h.headers["Content-Length"])).decode()
                    seen.append(what)
                    if what != "gallery open" or how == "ok":   # the step that may be skipped: a failure must not be
                        h.send_response(200); h.send_header("Content-Length", "0"); h.end_headers()
                    elif how == "garbage":
                        h.wfile.write(b"not http\r\n\r\n")
                    elif how != "drop":
                        h.send_error(int(how))
                    h.close_connection = True

                def log_message(h, *a):
                    pass
            srv = http.server.HTTPServer(("127.0.0.1", 0), Fake)
            threading.Thread(target=srv.serve_forever, daemon=True).start()
            d = pathlib.Path(tempfile.mkdtemp())
            (d / ".config/puffs").mkdir(parents=True)
            (d / ".config/puffs/config.json").write_text('{"token": "test"}')
            (d / "sleep").write_text("#!/bin/bash\n")
            (d / "sleep").chmod(0o755)
            send = d / "send"
            send.write_text(f'#!/bin/bash\nexec {sys.executable} {ROOT}/tools/show_one.py "$1" --host 127.0.0.1:{srv.server_port}\n')
            send.chmod(0o755)
            r = subprocess.run(["bash", str(self.SH), "--rounds", "2"], capture_output=True, text=True,
                               env={"PATH": f"{d}:/usr/bin:/bin", "HOME": str(d), "SHOW": str(send), "NO_LOG_WAIT": "1", "NOW_HM": "1200"})
            srv.shutdown(); srv.server_close()
            self.assertEqual((r.returncode, seen[-1], seen.count("gallery open")), (code, "gallery open", 1), (how, r.stdout, r.stderr))

    def test_no_stroke_starts_on_a_button(self):
        """Each stroke's start against the boxes that take a tap, on its own screen and on home (where it lands if a
        screen didn't open). Boxes: x1, y1, x2, y2 with the extra touch margin."""
        nav, mic = read("nav.c"), read("home_mic.h")
        for line in ("#define APPS_COL(c)  (233 + ((c) - 1) * 124)", "#define M_HOME_W 400", "#define CHAT_COL_X      40 "):
            self.assertIn(line, nav)
        self.assertRegex(mic, r"HOME_BTN_D    84\b")
        self.assertIn("lv_obj_set_ext_click_area(t, 10);", nav)
        self.assertRegex(read("watch.c"), r"#define CARD_W   386 ")
        home = [(45, 306, 141, 402), (325, 306, 421, 402)]          # Sonos, the mic
        col = lambda x1, x2: [(x1, 0, x2, 465)]                     # wherever it's scrolled to
        on = {"home": home, "apps": col(49, 417), "settings": col(33, 432), "chat": col(40, 425) + home, "gallery": [],
              "pals": [(0, 113, 465, 383)], "notes": [(193, 362, 273, 442)] ,
              "camplayer": [(120, 24, 346, 96)]}
        _, sent = self.run_pass()
        screen = "home"
        for c in sent:
            if c in on:
                screen = c
            if not c.startswith("stroke "):
                continue
            x, y = map(int, c.split()[1:3])
            for b in on[screen] + home:
                gap = max(b[0] - x, x - b[2], b[1] - y, y - b[3])
                self.assertGreaterEqual(gap, 20, (screen, c, b))


if __name__ == "__main__":
    unittest.main()
