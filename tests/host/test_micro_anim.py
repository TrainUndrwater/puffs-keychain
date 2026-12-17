"""Micro-animations (person, 17 Dec: picks #2, #3, #4, #5 and #10). The timing (micro_anim.c)
against the agreed numbers, every curve ending at rest, and the wiring: each plays once on its
event with its haptic preset, and nothing new runs while the screen is still."""
import ctypes, math, re, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


def src(name):
    return (FW / name).read_text()


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class Timing(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ma.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "micro_anim.c"), "-lm"], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        for f in ("ma_added_scale", "ma_added_opa", "ma_tick", "ma_shake_x", "ma_bolt_scale", "ma_squish_w",
                  "ma_unfurl", "ma_retract"):
            getattr(L, f).argtypes = [ctypes.c_int]
            getattr(L, f).restype = ctypes.c_float
        L.ma_squish_pos.argtypes = [ctypes.c_int, ctypes.c_float]
        L.ma_squish_pos.restype = ctypes.c_float
        L.ma_ring.argtypes = [ctypes.c_int, ctypes.POINTER(ctypes.c_float)]
        L.ma_ring.restype = ctypes.c_float
        f = ctypes.POINTER(ctypes.c_float)
        L.ma_confetti.argtypes = [ctypes.c_int, ctypes.c_int, f, f, f]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def peak(self, fn, t0, t1):
        return max(fn(t) for t in range(t0, t1))

    def test_added(self):
        L = self.L
        self.assertEqual(L.ma_added_scale(0), 0)
        self.assertAlmostEqual(L.ma_added_scale(280), 1, places=4)
        self.assertGreater(self.peak(L.ma_added_scale, 0, 280), 1.05)     # pops in with overshoot
        self.assertEqual((L.ma_tick(140), L.ma_tick(360)), (0, 1))         # the tick: 140 ms on, 220 ms long
        self.assertTrue(0 < L.ma_tick(250) < 1)
        self.assertEqual((L.ma_added_opa(1000), L.ma_added_opa(1350)), (1, 0))   # then it goes
        dx, dy, o = ctypes.c_float(), ctypes.c_float(), ctypes.c_float()
        ups = 0
        for i in range(8):
            L.ma_confetti(i, 120, dx, dy, o)
            ups += dy.value < 0
            self.assertEqual(o.value, 1)
            L.ma_confetti(i, 650, dx, dy, o)
            self.assertEqual(o.value, 0)                                   # faded out by 650 ms
            L.ma_confetti(i, 640, dx, dy, o)
            self.assertLess(abs(dx.value), 233)                            # stays on the glass
        self.assertEqual(ups, 8)                                           # they burst up and out
        L.ma_confetti(3, 200, dx, dy, o); y200 = dy.value
        L.ma_confetti(3, 600, dx, dy, o)
        self.assertGreater(dy.value, y200)                                 # then gravity brings them down

    def test_shake(self):
        L = self.L
        self.assertEqual((L.ma_shake_x(0), L.ma_shake_x(480)), (0, 0))
        xs = [L.ma_shake_x(t) for t in range(0, 481)]
        self.assertLessEqual(max(abs(x) for x in xs), 16)
        self.assertGreater(max(xs), 12)
        crossings = sum(1 for a, b in zip(xs, xs[1:]) if a > 0 >= b)
        self.assertEqual(crossings, 4)                                     # 4 times side to side
        self.assertGreater(max(xs[:120]), max(xs[360:]) * 2)               # decaying

    def test_bolt(self):
        L = self.L
        self.assertEqual(L.ma_bolt_scale(0), 0)
        self.assertAlmostEqual(self.peak(L.ma_bolt_scale, 0, 300), 1.3, places=2)
        self.assertAlmostEqual(L.ma_bolt_scale(300), 1, places=4)
        o = ctypes.c_float()
        L.ma_ring(10, ctypes.byref(o)); self.assertGreater(o.value, 0.9)
        d = L.ma_ring(380, ctypes.byref(o)); self.assertEqual(o.value, 0)  # gone by 380 ms
        self.assertGreater(d, 2)

    def test_squish(self):
        L = self.L
        travel = 24.0   # the 56 x 32 Settings switch
        self.assertEqual(L.ma_squish_pos(0, travel), 0)
        self.assertAlmostEqual(L.ma_squish_pos(450, travel), 1, places=4)
        over = self.peak(lambda t: L.ma_squish_pos(t, travel), 0, 450) - 1
        self.assertAlmostEqual(over * travel, 7, delta=0.3)                # overshoots ~7 px
        self.assertAlmostEqual(self.peak(L.ma_squish_w, 0, 300), 1.45, places=2)   # up to 1.45x mid-travel
        self.assertEqual((L.ma_squish_w(0), L.ma_squish_w(300), L.ma_squish_w(400)), (1, 1, 1))

    def test_arc(self):
        L = self.L
        self.assertEqual(L.ma_unfurl(0), 0)
        self.assertEqual(L.ma_unfurl(260), 1)
        self.assertAlmostEqual(self.peak(L.ma_unfurl, 0, 260), 1.06, delta=0.015)   # a slight overshoot
        self.assertEqual((L.ma_retract(0), L.ma_retract(200)), (1, 0))
        self.assertTrue(all(L.ma_retract(t) >= L.ma_retract(t + 1) for t in range(200)))


class TallerThickerBars(unittest.TestCase):
    """Person, 17 Dec 7:05 PM, on the bare arc (#10): "Equalizer lines should be taller and thicker,
    they're kind of hard to see right now. But I like this direction a lot." Bars 1.5x wider (5 -> 7.5
    px), quiet bars a 14 px line (was a 6 px dot), loud ones up to ~39 px (was 28), and none ever
    reaching the status row (the % and the orange badge, y 40..88) on home."""
    S = src("sprites.c")

    def d(self, name):
        return float(re.search(rf"#define {name}\s+\(?([-\d.]+)", self.S).group(1))

    def bars(self, span, loud):
        """The bars as voice_draw places them: (inner end x, y, outer end x, y, length) each."""
        R = 233 - self.d("V_INSET")
        band, edge, r = self.d("V_BAND"), self.d("V_BAR_EDGE"), self.d("V_BAR_W") / 2
        ri, rm = R - band, R - band / 2
        maxhl, minhl = band / 2 - r - edge, self.d("V_BAR_MIN") / 2 - r
        hl = maxhl if loud else minhl
        out = []
        for i in range(25):
            a = math.pi / 2 + (math.radians(108) / 2 - math.radians(108) * i / 24) * span
            ca, sa = math.cos(a), math.sin(a)
            rlo, rhi = ri + r + edge, R - r - edge
            if abs(rlo * ca) < self.d("V_ROW_HALF") and sa > 0.1:
                rlo = max(rlo, (233 - self.d("V_ROW_Y") + r) / sa)
            r0, r1 = max(rm - hl, rlo), min(rm + hl, rhi)
            out.append((233 + r0 * ca, 233 - r0 * sa, 233 + r1 * ca, 233 - r1 * sa, r1 - r0 + 2 * r))
        return out

    def test_thicker(self):
        self.assertEqual(self.d("V_BAR_W"), 7.5)                           # was 5
        self.assertIn("float bar_r = V_BAR_W / 2.0f;", self.S)
        gap = math.radians(108) / 24 * (233 - self.d("V_BAND")) - self.d("V_BAR_W")
        self.assertGreater(gap, 6)                                         # still a clear gap between bars

    def test_taller(self):
        quiet = self.bars(1, False)
        self.assertTrue(all(b[4] >= 13.5 for b in quiet))                  # quiet: a 14 px line (was a 6 px dot)
        loud = max(b[4] for b in self.bars(1, True))
        self.assertGreaterEqual(loud, 38)                                  # loud: ~39 px (was 28)
        self.assertIn("float minhl = V_BAR_MIN / 2.0f - bar_r;", self.S)

    def test_never_over_the_status_row(self):
        r = self.d("V_BAR_W") / 2
        for span in (0.5, 1.0, 1.07):
            for x0, y0, x1, y1, _ in self.bars(span, True):
                if 233 - 65 - r <= x0 <= 233 + 65 + r:                      # over the % and the badge
                    self.assertLessEqual(y0 + r, 40.01, (span, x0, y0))
                self.assertGreaterEqual(y1 - r, -0.01)                     # and inside the glass at the top
                self.assertLessEqual(math.hypot(x1 - 233, y1 - 233) + r, 233.01)


class Wiring(unittest.TestCase):
    def test_added_from_the_bridge(self):
        t, m = src("talk.c"), src("main.c")
        self.assertIn('cJSON_IsTrue(cJSON_GetObjectItem(r, "added"))', t)
        self.assertIn("s_res_added = false;", t)                           # every ask starts clean
        self.assertIn("if (talk_result_added() && !ask_dismissed) ui_micro_added(", m)
        u = body(src("ui_micro.c"), "void ui_micro_added(", "\n}\n")
        self.assertIn('ui_micro_buzz("Success", true)', u)

    def test_nope_on_failure(self):
        fail = body(src("nav.c"), "void nav_chat_fail(", "\n}\n")
        self.assertIn("ui_micro_shake(lv_obj_get_parent(lv_obj_get_parent(s_live)), false)", fail)
        m = src("main.c")
        self.assertIn('ui_micro_buzz("Error", true)', m)   # Failure folded into Error (owner, 16 Dec 7:25 PM)
        self.assertIn("avatar_shake_status();", m)
        self.assertIn("lv_obj_set_style_translate_x(o,", src("ui_micro.c"))   # translate_x only

    def test_bolt_on_the_plug_in_edge_only(self):
        m = src("main.c")
        self.assertIn("bool plugged_edge = p.ok && was_batt == 1 && !on_battery;", m)   # never at boot (-1)
        pop = body(m, "if (p.ok && plugged_edge) {", "}")
        for call in ("avatar_bolt_pop();", "nav_bolt_pop(", 'ui_micro_buzz(HL_CLICK, false);'):
            self.assertIn(call, pop)

    def test_every_settings_switch_squishes(self):
        sw = body(src("nav.c"), "static lv_obj_t *m_switch(", "\n}\n")
        self.assertIn("ui_micro_squish_switch(sw);", sw)
        u = src("ui_micro.c")
        self.assertIn('ui_micro_buzz(HL_CLICK, false)', u)                 # a touch: always, like the Silent pill

    def test_silent_rule(self):
        buzz = body(src("ui_micro.c"), "void ui_micro_buzz(", "\n}\n")
        self.assertIn("if (only_silent && !audio_incognito()) return;", buzz)
        self.assertIn("haptic_lab_seq(i, &q);", buzz)                     # the person's own tuning

    def test_one_shot(self):
        """Every effect is a single lv_anim with an end: no repeat, no timer of its own."""
        u = src("ui_micro.c")
        self.assertNotIn("lv_anim_set_repeat_count", u)
        self.assertNotIn("lv_timer_create", u)
        self.assertEqual(u.count("lv_anim_start(&a);"), u.count("lv_anim_set_completed_cb(&a,"))

    def test_arc_unfurls_and_retracts(self):
        s = src("sprites.c")
        self.assertIn("ma_unfurl((int)((now - s_vo_on_us) / 1000))", s)
        self.assertIn("s_vo_span_off * ma_retract(off_ms)", s)
        self.assertIn("* s_vo_span;", body(s, "static void voice_draw(", "\n}\n"))


if __name__ == "__main__":
    unittest.main()
