"""The tear meter (27 Dec, a counters-only build): every frame on every screen judged against the panel's scan on its
real numbers (rows, first strip sent, frame done, last TE pulse) with te_pace_safe_p, summed per movement into a
"tear: <name> ..." line after ui_meas's fps line. The verdict's arithmetic, the wiring in board.c (measurement only:
it never holds a strip) and a begin/end for every movement the pass covers."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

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
        self.assertIn('"tear: %s%s%s %u frames, %.1f fps, %d%% at risk, %d%% waited, us/row %d"', m)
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
        "music.c": ["speakers scroll", "music recent scroll", "music volume scroll", "music page", "music volume page",
                    "music art", "speakers sheet open"],
        "gallery.c": ["gallery scroll", "gallery grow", "gallery page", "gallery drag", "gallery shrink", "gallery close"],
        "watch.c": ["alerts pull", "alerts close", "alerts card drag", "alerts scroll"],
        "home_watch.c": ["watch stack"],
        "voicechat.c": ["talk bar", "talk bar fold"],
        "camplay.c": ["camera clip"],
        "cam_alert.c": ["camera player"],
        "sprites.c": ["face loop"],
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
        self.assertIn("#if defined(CONFIG_PUFFS_TEAR_METER) && CONFIG_PUFFS_TEAR_METER", s[i - 600:i])

    def test_pass_script(self):
        p = (ROOT / "tools" / "tear_pass.sh").read_text()
        for c in ("chatscroll", "alertdrag", "watchdrag", "camplayer", "musicvol 1", "musicsheet 1", "gallery open",
                  "palnext", "notes", "talkbar 1", "talkdemo", "stroke 233 380 233 160 220"):
            self.assertIn(f'"{c}|', p)
        self.assertNotIn("sonos", p.lower().replace("sonos logo", ""))
        self.assertIn("for pass in 1 2", p)


if __name__ == "__main__":
    unittest.main()
