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
        """The bars as voice_draw places them (12 px wide, square ends since 17 Dec 9:58 PM):
        (angle cos, sin, r0, r1, length) each."""
        R = 233 - self.d("V_INSET")
        band, edge, hw = self.d("V_BAND"), self.d("V_BAR_EDGE"), self.d("V_BAR_W") / 2
        ri, rm = R - band, R - band / 2
        maxhl, minhl = band / 2 - edge, self.d("V_BAR_MIN") / 2
        hl = maxhl if loud else minhl
        out = []
        for i in range(25):
            a = math.pi / 2 + (math.radians(108) / 2 - math.radians(108) * i / 24) * span
            ca, sa = math.cos(a), math.sin(a)
            rlo, rhi = ri + edge, math.sqrt((R - edge) ** 2 - hw * hw)
            if abs(rlo * ca) < self.d("V_ROW_HALF") and sa > 0.1:
                rlo = max(rlo, (233 - self.d("V_ROW_Y") + hw * abs(ca)) / sa)
            r0, r1 = max(rm - hl, rlo), min(rm + hl, rhi)
            out.append((ca, sa, r0, r1, r1 - r0))
        return out

    def corners(self, ca, sa, r0, r1):
        hw = self.d("V_BAR_W") / 2
        return [(233 + r * ca + k * sa * hw, 233 - r * sa + k * ca * hw) for r in (r0, r1) for k in (-1, 1)]

    def test_thicker(self):
        self.assertEqual(self.d("V_BAR_W"), 12)                            # 7.5 round, then 12 square (17 Dec 9:58 PM)
        self.assertIn("float hw = V_BAR_W / 2.0f;", self.S)
        self.assertIn("vbar(t, cx, cy, ca, sa, r0, r1, hw, purple);", self.S)   # a rectangle: right angles
        self.assertNotIn("vdisc(", self.S)                                 # no round ends left
        # neighbours never merge: the narrowest gap is at the bars' inner ends (~3 px), ~6 px at the rim
        for span in (1.0, 1.07):
            b = self.bars(span, True)
            step = math.radians(108) / 24 * span
            gap = min(2 * r0 * math.sin(step / 2) for _, _, r0, _, _ in b) - self.d("V_BAR_W")
            self.assertGreater(gap, 2.5)

    def test_taller(self):
        quiet = self.bars(1, False)
        self.assertTrue(all(b[4] >= 13.5 for b in quiet))                  # quiet: a 14 px bar
        loud = max(b[4] for b in self.bars(1, True))
        self.assertGreaterEqual(loud, 38)                                  # loud: ~39 px
        self.assertIn("float minhl = V_BAR_MIN / 2.0f;", self.S)

    def test_never_over_the_status_row(self):
        for span in (0.5, 1.0, 1.07):
            for ca, sa, r0, r1, _ in self.bars(span, True):
                for x, y in self.corners(ca, sa, r0, r1):
                    if 233 - 65 <= x <= 233 + 65:                          # over the % and the badge
                        self.assertLessEqual(y, self.d("V_ROW_Y") + 0.01, (span, x, y))   # the row's top (45 since 19 Dec)
                    self.assertLessEqual(math.hypot(x - 233, y - 233), 233.01)   # inside the glass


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
        self.assertIn('ui_micro_buzz("Error", false)', m)   # Failure folded into Error (owner, 16 Dec 7:25 PM), always (17 Dec 4:07 PM)
        self.assertIn("avatar_shake_status();", m)
        self.assertIn("lv_obj_set_style_translate_x(o,", src("ui_micro.c"))   # translate_x only

    def test_bolt_on_the_plug_in_edge_only(self):
        m = src("main.c")
        self.assertIn("bool plugged_edge = p.ok && was_batt == 1 && !on_battery;", m)   # never at boot (-1)
        pop = body(m, "if (p.ok && plugged_edge) {", "}")
        for call in ("avatar_bolt_pop();",):   # (the drawer's hidden bolt went with its row, 28 Dec)
            self.assertIn(call, pop)
        self.assertNotIn("ui_micro_buzz(HL_CLICK, false);", pop)   # Music up instead (19 Dec 3:41 PM, test_plug_buzz)

    def test_every_settings_switch_squishes(self):
        sw = body(src("nav.c"), "static lv_obj_t *m_switch(", "\n}\n")
        self.assertIn("ui_micro_squish_switch(sw);", sw)
        u = src("ui_micro.c")
        self.assertIn('tap_now();   // the standard tap', u)                 # a touch: the standard tap, through the gate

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


class ActionAnimations(unittest.TestCase):
    """Person, 17 Dec 06:13: action animations 1 (Yes press), 2 (No press) and 9 (To-do done), plus the
    E (Draft reply's envelope) and G (Snooze's clock) icons: "everything else needs to be within the
    buttons too". Timing against the brief, every curve back at rest, and the wiring in the one shared
    answer pill (nav.c chat_pill)."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ma2.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "micro_anim.c"), "-lm"], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        for f in ("ma_press_word", "ma_mark", "ma_no_x", "ma_todo_box", "ma_todo_tick", "ma_todo_line",
                  "ma_flap", "ma_seal", "ma_rattle_deg", "ma_hop"):
            getattr(L, f).argtypes = [ctypes.c_int]
            getattr(L, f).restype = ctypes.c_float
        L.ma_press_scale.argtypes = [ctypes.c_int, ctypes.c_bool]
        L.ma_press_scale.restype = ctypes.c_float
        f = ctypes.POINTER(ctypes.c_float)
        L.ma_z.argtypes = [ctypes.c_int, f, f]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_yes_press(self):
        L = self.L
        self.assertAlmostEqual(min(L.ma_press_scale(t, True) for t in range(400)), 0.92, places=3)   # squish
        peak = max(L.ma_press_scale(t, True) for t in range(90, 400))
        self.assertTrue(1.0 < peak <= 1.035)                                 # bounces back, barely past its bounds
        self.assertEqual((L.ma_press_scale(0, True), L.ma_press_scale(400, True)), (1, 1))
        self.assertEqual((L.ma_press_word(0), L.ma_press_word(120)), (1, 0))  # the word fades in ~120 ms
        self.assertEqual((L.ma_mark(120), L.ma_mark(340)), (0, 1))           # the tick: 220 ms

    def test_no_press(self):
        L = self.L
        self.assertLessEqual(max(L.ma_press_scale(t, False) for t in range(600)), 1.0)   # never past full size
        xs = [L.ma_no_x(t) for t in range(0, 600)]
        self.assertLessEqual(max(abs(x) for x in xs), 7)                     # a 7 px shake-off
        self.assertEqual(sum(1 for a, b in zip(xs, xs[1:]) if a > 0 >= b), 2)   # two shakes
        self.assertEqual((xs[0], L.ma_no_x(530)), (0, 0))

    def test_todo(self):
        L = self.L
        self.assertEqual((L.ma_todo_box(0), L.ma_todo_box(200)), (0, 1))
        self.assertGreater(max(L.ma_todo_box(t) for t in range(200)), 1.05)
        self.assertEqual((L.ma_todo_line(150), L.ma_todo_line(450)), (0, 1))  # the line across: ~300 ms
        self.assertEqual(L.ma_todo_tick(300), 1)

    def test_envelope_and_clock(self):
        L = self.L
        self.assertEqual((L.ma_flap(60), L.ma_flap(320)), (0, 1))            # the flap shuts in ~260 ms
        self.assertEqual((L.ma_seal(300), L.ma_seal(520)), (0, 1))           # then the seal pops (~220 ms)
        degs = [L.ma_rattle_deg(t) for t in range(0, 600)]
        self.assertLessEqual(max(abs(d) for d in degs), 18)
        self.assertEqual(sum(1 for a, b in zip(degs, degs[1:]) if a > 0 >= b), 4)   # 4 wobbles over ~460 ms
        self.assertEqual((L.ma_rattle_deg(550), L.ma_hop(550)), (0, 0))
        self.assertLess(min(L.ma_hop(t) for t in range(600)), -3)             # a little hop
        rise, opa = ctypes.c_float(), ctypes.c_float()
        L.ma_z(300, ctypes.byref(rise), ctypes.byref(opa)); self.assertGreater(opa.value, 0.5)
        L.ma_z(550, ctypes.byref(rise), ctypes.byref(opa)); self.assertEqual(opa.value, 0)   # the z fades out

    def test_wired_into_the_shared_pill(self):
        nav = src("nav.c")
        pill = body(nav, "static void chat_pill(", "\n}\n")
        self.assertIn("if (color == 0x30D158 || color == 0xFF453A) ui_micro_answer_attach(b, color == 0x30D158, l, word);", pill)
        cb = body(nav, "static void chat_pill_cb(", "\n}\n")
        self.assertLess(cb.index("s_tap_new = true;"), cb.index("ui_micro_answer_play(lv_event_get_target(e));"))
        self.assertIn('if (!strcmp(p->word, "Done"))', cb)
        self.assertIn("ui_micro_todo_done(l);", cb)
        self.assertIn("app_post(EV_CHAT_TAP, 0);", cb)                        # the action still goes at once

    def test_inside_the_button(self):
        u = src("ui_micro.c")
        self.assertIn('!strcmp(text, "Draft reply") ? ICON_ENVELOPE : !strcmp(text, "Snooze") ? ICON_CLOCK', u)
        self.assertIn("if (zy < a.y1 + 2) zy = a.y1 + 2;   // inside the button", u)
        self.assertIn("ui_micro_tap();   // Click, as for any tap", u)
        play = body(u, "void ui_micro_answer_play(", "\n}\n")
        self.assertIn("if (!s || s->t >= 0) return;", play)                 # once per pill
        done = body(u, "static void answer_done(", "\n}\n")
        self.assertIn("LV_STYLE_TRANSFORM_SCALE_X", done)                    # no transform left at rest
        todo = body(u, "bool ui_micro_todo_done(", "\n}\n")
        self.assertIn("lv_screen_active()) return false;   // nothing seen: skip", todo)
        self.assertIn('ui_micro_buzz("Success", true);', todo)
        self.assertIn("lv_anim_delete(s, todo_exec);", u)                    # a cleared chat stops it first
