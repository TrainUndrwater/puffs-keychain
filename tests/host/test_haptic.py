"""Haptics (DA7280 + G1040003D LRA, 16 Dec): the register maths against the datasheet's own
formulas and worked numbers, every pattern safe to play, the pin search, and the wiring into the
firmware. Runs in tools/preflash.sh with the rest of tests/host, so a broken pattern blocks a flash."""
import ctypes, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class Step(ctypes.Structure):
    _fields_ = [("level", ctypes.c_uint8), ("ms", ctypes.c_uint16)]


class Pattern(ctypes.Structure):
    _fields_ = [("name", ctypes.c_char_p), ("n", ctypes.c_uint8), ("steps", Step * 8)]


class Reg(ctypes.Structure):
    _fields_ = [("reg", ctypes.c_uint8), ("val", ctypes.c_uint8)]


class Pins(ctypes.Structure):
    _fields_ = [("sda", ctypes.c_int8), ("scl", ctypes.c_int8)]


class Motor(ctypes.Structure):
    _fields_ = [(k, ctypes.c_float) for k in ("nom_vrms", "abs_vpeak", "imax_ma", "ohms", "freq_hz")]


NAMES = ["tap", "silent_on", "silent_off", "answer", "listen", "error", "alert", "test"]


class HapticLogic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "h.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "haptic_logic.c")], check=True)
        L = cls.lib = ctypes.CDLL(str(so))
        for f in ("da_nommax", "da_absmax", "da_imax"):
            getattr(L, f).argtypes = [ctypes.c_float]
            getattr(L, f).restype = ctypes.c_uint8
        L.da_v2i.argtypes = [ctypes.c_float, ctypes.c_uint8]
        L.da_v2i.restype = ctypes.c_uint16
        L.da_lra_per.argtypes = [ctypes.c_float]
        L.da_lra_per.restype = ctypes.c_uint16
        L.haptic_pattern.restype = ctypes.POINTER(Pattern)
        L.haptic_pattern_check.argtypes = [ctypes.POINTER(Pattern)]
        L.haptic_pattern_check.restype = ctypes.c_char_p
        L.haptic_pattern_ms.argtypes = [ctypes.POINTER(Pattern)]
        L.haptic_find.argtypes = [ctypes.c_char_p]
        L.haptic_scale.argtypes = [ctypes.c_uint8, ctypes.c_int]
        L.haptic_scale.restype = ctypes.c_uint8
        L.haptic_config_regs.argtypes = [ctypes.POINTER(Motor), ctypes.POINTER(Reg), ctypes.c_size_t]
        L.haptic_config_regs.restype = ctypes.c_size_t
        L.haptic_pin_candidates.argtypes = [ctypes.POINTER(Pins), ctypes.c_size_t]
        L.haptic_pin_candidates.restype = ctypes.c_size_t

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    # ---- datasheet formulas (rev 3.0, 5.6.2)
    def test_reset_defaults_round_trip(self):
        # the register reset values decode to sane numbers: NOMMAX 0x5A = 2.106 V (SparkFun's nominal)
        self.assertEqual(self.lib.da_nommax(2.106), 0x5A)
        self.assertEqual(self.lib.da_absmax(2.26), 96)
        self.assertEqual(self.lib.da_nommax(0), 0)
        self.assertEqual(self.lib.da_absmax(99), 255)   # clamps, never wraps

    def test_imax(self):
        self.assertEqual(self.lib.da_imax(165.4), 19)   # (165.4-28.6)/7.2 = 19.0
        self.assertEqual(self.lib.da_imax(0), 0)
        self.assertEqual(self.lib.da_imax(1000), 31)    # 5 bits

    def test_v2i_and_period(self):
        self.assertEqual(self.lib.da_v2i(13.8, 19), 197)        # 13.8*(19+4)/1.6104 = 197.1
        self.assertEqual(self.lib.da_lra_per(170), 4412)        # 1/(170*1333.32e-9) = 4411.8
        # the reset value of LRA_PER (0x21, 0x4F) is 4303 = 174.3 Hz: ours is close, as it should be
        self.assertAlmostEqual(1 / (4412 * 1333.32e-9), 170, delta=0.1)

    def test_config_sequence(self):
        regs = (Reg * 16)()
        n = self.lib.haptic_config_regs(Motor(2.106, 2.26, 165.4, 13.8, 170), regs, 16)
        seq = [(r.reg, r.val) for r in regs[:n]]
        d = dict(seq)
        self.assertEqual(seq[0], (0x22, 0))                     # inactive first
        self.assertEqual(d[0x13], 0x18)                         # LRA, BEMF, tracking; rapid stop per pattern; no accel (E_WARNING) or PID
        self.assertEqual((d[0x0C], d[0x0D], d[0x0E]), (0x5A, 96, 19))
        self.assertEqual((d[0x0F], d[0x10]), (0, 197))
        self.assertEqual((d[0x0A] << 7) | d[0x0B], 4412)
        self.assertLess(d[0x0B], 0x80)                          # LRA_PER_L is 7 bits
        keys = [r for r, _ in seq]
        self.assertLess(keys.index(0x0E), keys.index(0x0F))    # IMAX before V2I (V2I uses it)
        self.assertEqual(seq[-1], (0x03, 0xFF))                 # faults cleared last

    # ---- patterns
    def test_every_pattern_is_safe(self):
        for i, name in enumerate(NAMES):
            p = self.lib.haptic_pattern(i)
            self.assertTrue(p, name)
            self.assertEqual(p.contents.name.decode(), name)
            self.assertIsNone(self.lib.haptic_pattern_check(p), name)
            self.assertLessEqual(self.lib.haptic_pattern_ms(p), 2000, name)
            self.assertEqual(self.lib.haptic_find(name.encode()), i)
        self.assertFalse(self.lib.haptic_pattern(len(NAMES)))
        self.assertEqual(self.lib.haptic_find(b"nope"), -1)

    def test_check_catches_bad_patterns(self):
        def chk(steps, name=b"x"):
            p = Pattern(name, len(steps))
            for i, (lv, ms) in enumerate(steps):
                p.steps[i] = Step(lv, ms)
            r = self.lib.haptic_pattern_check(ctypes.byref(p))
            return r.decode() if r else None
        self.assertIsNone(chk([(127, 20)]))
        self.assertEqual(chk([(0, 20), (127, 20)]), "starts silent")
        self.assertEqual(chk([(127, 20), (0, 20)]), "ends silent")
        self.assertEqual(chk([(200, 20)]), "level over 127")
        self.assertEqual(chk([(127, 5)]), "step too short to feel")
        self.assertEqual(chk([(127, 1000), (0, 100), (127, 1000)]), "too long")
        self.assertEqual(chk([]), "step count")

    def test_two_taps_feel_like_two(self):
        # the LRA rings ~20 ms after the drive stops: a gap shorter than ~50 ms blurs two taps into one
        for i, name in enumerate(NAMES):
            p = self.lib.haptic_pattern(i).contents
            for s in p.steps[:p.n]:
                if s.level == 0:
                    self.assertGreaterEqual(s.ms, 50, name)

    def test_silent_on_is_the_crisp_switch(self):
        # 16 Dec 6:00 PM: closer to an iPhone's ring switch: two short firm taps
        on = self.lib.haptic_pattern(1).contents
        self.assertEqual([(s.level, s.ms) for s in on.steps[:on.n]], [(127, 25), (0, 70), (127, 25)])

    def test_silent_on_and_off_differ(self):
        on = self.lib.haptic_pattern(1).contents
        off = self.lib.haptic_pattern(2).contents
        self.assertEqual(sum(1 for s in on.steps[:on.n] if s.level), 2)   # two taps
        self.assertEqual(sum(1 for s in off.steps[:off.n] if s.level), 1)  # one
        self.assertLess(max(s.level for s in off.steps[:off.n]), 127)    # and lighter

    def test_strength_scale(self):
        S = self.lib.haptic_scale
        self.assertEqual(S(127, 100), 127)
        self.assertEqual(S(127, 50), 64)
        self.assertEqual(S(127, 0), 0)
        self.assertEqual(S(127, 150), 127)
        self.assertEqual(S(127, -5), 0)

    # ---- where the motor is
    def test_pin_candidates(self):
        c = (Pins * 8)()
        n = self.lib.haptic_pin_candidates(c, 8)
        pairs = [(p.sda, p.scl) for p in c[:n]]
        self.assertEqual(pairs[0], (17, 18))                     # the wiring guide's pair first
        self.assertIn((18, 17), pairs)                           # swapped wires still work
        self.assertEqual(len(set(pairs)), 6)                     # every ordered pair of 16/17/18
        for sda, scl in pairs:
            self.assertNotEqual(sda, scl)
            self.assertTrue({sda, scl} <= {16, 17, 18})          # never UART0, the I2C bus or USB


class HapticWiring(unittest.TestCase):
    def test_built_and_started(self):
        self.assertIn('"haptic.c" "haptic_logic.c"', (FW / "CMakeLists.txt").read_text())
        self.assertIn("haptic_start();", (FW / "main.c").read_text())

    def test_own_bus_not_the_board_bus(self):
        src = (FW / "haptic.c").read_text()
        self.assertIn(".i2c_port = -1", src)                     # a free controller, not the BSP's
        self.assertNotIn("board_i2c()", src)
        self.assertIn("DA_MODE_DRO", src)
        self.assertIn("drive_off();", src)                       # always stops the drive

    def test_silent_tap_buzzes_but_mac_quiet_does_not(self):
        nav = (FW / "nav.c").read_text()
        cb = nav[nav.index("static void incog_cb"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn("haptic_play(audio_incognito() ? HAPTIC_SILENT_ON : HAPTIC_SILENT_OFF);", cb)
        quiet = nav[nav.index('!strcmp(what, "quiet")'):]
        quiet = quiet[:quiet.index("return true;")]
        self.assertNotIn("haptic_play", quiet)                   # overnight Mac toggles stay still

    def test_answer_buzz_only_in_silent(self):
        m = (FW / "main.c").read_text()
        self.assertIn("if (audio_incognito()) haptic_play(HAPTIC_ANSWER);", m)
        self.assertEqual(m.count("haptic_play("), 1)            # nothing else buzzes yet

    def test_device_test_hooks(self):
        t = (FW / "test.c").read_text()
        for c in ('"haptic info"', '"haptic play %23s"', '"haptic vibe %23s"', '"haptic strength %d"'):
            self.assertIn(c, t)
        self.assertIn("reply[512]", (FW / "sync.c").read_text())   # "haptic info" fits (512 since 462c535)


# ---------------------------------------------------------------- the Haptics lab (haptic_lab_logic.c)
class LStep(ctypes.Structure):
    _fields_ = [("level", ctypes.c_int16), ("ms", ctypes.c_uint16)]


class Seq(ctypes.Structure):
    _fields_ = [("n", ctypes.c_uint8), ("sharp", ctypes.c_int8), ("s", LStep * 64)]


class Preset(ctypes.Structure):
    _fields_ = [("name", ctypes.c_char_p), ("sub", ctypes.c_char_p), ("brake", ctypes.c_bool),
                ("n", ctypes.c_uint8), ("s", LStep * 32)]


class Tune(ctypes.Structure):
    _fields_ = [("strength", ctypes.c_uint8), ("tempo", ctypes.c_uint8), ("brake", ctypes.c_uint8),
                ("sharp", ctypes.c_uint8)]


class Make(ctypes.Structure):
    _fields_ = [("strength", ctypes.c_uint8), ("len", ctypes.c_uint16), ("gap", ctypes.c_uint16),
                ("repeats", ctypes.c_uint8), ("brake", ctypes.c_uint8), ("shape", ctypes.c_uint8),
                ("sharp", ctypes.c_uint8)]


LAB = ["Silent on", "UI (every tap)", "Success", "Start", "Stop", "Error", "Heartbeat", "Purr on",
       "Purr off", "Purr, quick"]   # Long and Silent, three gone (owner, 16 Dec 8:17 PM)   # Music up / down / up, fast gone (owner, 17 Dec 1:04 PM)
BRAKE = (-100, 6)


def steps(q):
    return [(s.level, s.ms) for s in q.s[:q.n]]


class HapticLab(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "lab.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "haptic_lab_logic.c"),
                        str(FW / "haptic_logic.c")], check=True)
        L = cls.lib = ctypes.CDLL(str(so))
        L.hl_preset.restype = ctypes.POINTER(Preset)
        L.hl_preset_find.argtypes = [ctypes.c_char_p]
        L.hl_check.argtypes = [ctypes.POINTER(Seq)]
        L.hl_check.restype = ctypes.c_char_p
        L.hl_seq_ms.argtypes = [ctypes.POINTER(Seq)]
        L.hl_add_brake.argtypes = [ctypes.POINTER(Seq), ctypes.POINTER(Seq), ctypes.c_int, ctypes.c_int]
        L.hl_add_brake.restype = ctypes.c_bool
        L.hl_tune_default.argtypes = [ctypes.POINTER(Preset)]
        L.hl_tune_default.restype = Tune
        L.hl_tune_is_default.argtypes = [ctypes.POINTER(Preset), ctypes.POINTER(Tune)]
        L.hl_tune_is_default.restype = ctypes.c_bool
        L.hl_tune_apply.argtypes = [ctypes.POINTER(Preset), ctypes.POINTER(Tune), ctypes.POINTER(Seq)]
        L.hl_make_build.argtypes = [ctypes.POINTER(Make), ctypes.POINTER(Seq)]
        L.hl_make_caption.argtypes = [ctypes.POINTER(Make), ctypes.c_int, ctypes.c_char_p, ctypes.c_size_t]
        L.hl_log_line.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_char_p,
                                  ctypes.POINTER(Seq), ctypes.c_int, ctypes.c_char_p]
        L.haptic_pattern.restype = ctypes.POINTER(Pattern)
        L.hl_wm_snippet.argtypes = [ctypes.POINTER(Seq), ctypes.POINTER(ctypes.c_uint8), ctypes.c_int]
        L.hl_wm_build.argtypes = [ctypes.POINTER(Seq), ctypes.c_int, ctypes.c_int,
                                  ctypes.POINTER(ctypes.c_uint8), ctypes.POINTER(ctypes.c_int8)]
        L.hl_wm_ms.argtypes = [ctypes.POINTER(Seq)]
        L.hl_seq_hash.argtypes = [ctypes.POINTER(Seq)]
        L.hl_seq_hash.restype = ctypes.c_uint32

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def preset(self, name):
        i = self.lib.hl_preset_find(name.encode())
        self.assertGreaterEqual(i, 0, name)
        return i, self.lib.hl_preset(i)

    def test_multi_pulse_presets_play_each_pulse(self):
        """Owner, 20 Dec 12:24 PM: Start and Silent on felt like one pulse. Every multi-pulse preset: N
        drive runs, a brake after each where the preset brakes, a real gap (>= 60 ms) between them, and
        (the player, haptic.c) each pulse after a braked pause starts fresh, from standby, with its kick."""
        seen = set()
        for i in range(self.lib.hl_preset_count()):
            p = self.lib.hl_preset(i)
            name = p.contents.name.decode()
            raw = [(s.level, s.ms) for s in p.contents.s[:p.contents.n]]
            runs = sum(1 for k, (l, _) in enumerate(raw) if l > 0 and (k == 0 or raw[k - 1][0] <= 0))
            if runs < 2:
                continue
            q = steps(self.tuned(p))
            # the player: a brake followed by a pause leaves the chip in standby; the next pulse is a fresh start
            fresh, idle = 1, False
            for k, (l, ms) in enumerate(q):
                if k and l < 0:
                    if k + 1 < len(q) and q[k + 1][0] == 0:
                        idle = True
                elif idle and l > 0:
                    fresh += 1
                    idle = False
                    self.assertGreaterEqual(q[k - 1][1], 60, name)   # a real gap before it
            drives = [k for k, (l, _) in enumerate(q) if l > 0]
            self.assertEqual(len(drives), runs, name)
            if p.contents.brake:
                for k in drives:
                    self.assertLess(q[k + 1][0], 0, (name, "a brake after each pulse"))
                self.assertEqual(fresh, runs, (name, "each pulse starts fresh"))
            seen.add(name)
        self.assertTrue({"Start", "Silent on", "Success", "Error"} <= seen, seen)
        src = (FW / "haptic.c").read_text()
        self.assertIn("if (i + 1 < q->n && q->s[i + 1].level != 0) {", src)
        self.assertIn("} else idle = true;", src)
        self.assertIn("} else if (idle && q->s[i].level > 0) {   // a pulse after a braked pause: a fresh start", src)

    def tuned(self, p, strength=100, tempo=100, brake=None):
        t = self.lib.hl_tune_default(p)
        t.strength, t.tempo = strength, tempo
        if brake is not None:
            t.brake = brake
        q = Seq()
        self.lib.hl_tune_apply(p, ctypes.byref(t), ctypes.byref(q))
        return q

    def check(self, q):
        r = self.lib.hl_check(ctypes.byref(q))
        return r.decode() if r else None

    def seq(self, pairs):
        q = Seq(len(pairs))
        for i, (lv, ms) in enumerate(pairs):
            q.s[i] = LStep(lv, ms)
        return q

    # ---- the library
    def test_presets_in_order_and_safe(self):
        self.assertEqual(self.lib.hl_preset_count(), len(LAB))
        for i, name in enumerate(LAB):
            p = self.lib.hl_preset(i).contents
            self.assertEqual(p.name.decode(), name)
            self.assertTrue(p.sub)
            for brake in (0, 1):
                q = self.tuned(self.lib.hl_preset(i), brake=brake)
                self.assertIsNone(self.check(q), (name, brake))

    def test_preset_numbers(self):
        def raw(name):
            _, p = self.preset(name)
            return [(s.level, s.ms) for s in p.contents.s[:p.contents.n]]
        self.assertEqual(raw("UI (every tap)"), [(104, 4)])   # 30 % stronger (10:03 PM);                 # one cycle, then 30 % shorter (owner 7:37 PM)
        self.assertEqual(raw("Start"), [(127, 4), (0, 70), (127, 4)])   # click click
        self.assertEqual(raw("Success"), [(70, 25), (0, 60), (127, 35)])   # kept exactly
        for gone in ("Tap", "Double tap", "Failure", "Retry", "Notification", "Music up", "Music down", "Music up, fast"):
            self.assertEqual(self.lib.hl_preset_find(gone.encode()), -1, gone)
        self.assertEqual(raw("Heartbeat"), [(127, 25), (0, 90), (80, 25), (0, 400), (127, 25), (0, 90), (80, 25)])
        purr = raw("Purr on")
        self.assertEqual(len(purr), 30)                          # more steps than the firmware's patterns allow
        self.assertEqual(sum(ms for _, ms in purr), 600)
        lv = [l for l, _ in purr]
        self.assertTrue(lv[0] < 50 and lv[-1] == 127 and lv == sorted(lv))   # fade to swell (10:17 PM)
        self.assertEqual([l for l, _ in raw("Purr off")], lv[::-1])   # swell to fade (10:17 PM)
        q = raw("Purr, quick")   # 10:10 PM: half as long, low for 60 %, then the swell to full
        self.assertEqual(sum(ms for _, ms in q), 300)
        self.assertTrue(max(l for l, _ in q[:9]) < 60 and q[-1][0] == 127 and [l for l, _ in q] == sorted(l for l, _ in q))
        self.assertTrue(self.preset("UI (every tap)")[1].contents.brake)  # Click comes with its brake

    def test_silent_switch_is_the_real_buzz(self):
        _, p = self.preset("Silent on")
        self.assertEqual(self.lib.hl_preset_find(b"Silent on"), 0)
        fw = self.lib.haptic_pattern(1).contents                 # HAPTIC_SILENT_ON
        self.assertEqual([(s.level, s.ms) for s in p.contents.s[:p.contents.n]],
                         [(s.level, s.ms) for s in fw.steps[:fw.n]])
        self.assertTrue(p.contents.brake)
        self.assertEqual(steps(self.tuned(p)), [(127, 25), BRAKE, (0, 70), (127, 25), BRAKE])

    # ---- the safety check
    def test_check(self):
        self.assertIsNone(self.check(self.seq([(127, 12), BRAKE])))
        self.assertEqual(self.check(self.seq([BRAKE, (127, 20)])), "starts silent")
        self.assertEqual(self.check(self.seq([(127, 20), (0, 20)])), "ends silent")
        self.assertEqual(self.check(self.seq([(128, 20)])), "level over 127")
        self.assertEqual(self.check(self.seq([(127, 20), (0, 30), (-100, 6), (127, 20)])), "brake not after a pulse")
        self.assertEqual(self.check(self.seq([(127, 20), (-100, 20)])), "brake length")
        self.assertEqual(self.check(self.seq([(127, 20), (-128, 6)])), "brake over 127")
        self.assertEqual(self.check(self.seq([(127, 3)])), "step too short to feel")
        self.assertIsNone(self.check(self.seq([(127, 4)])))                       # Click
        self.assertEqual(self.check(self.seq([(127, 20), (0, 8), (127, 20)])), "step too short to feel")
        self.assertEqual(self.check(self.seq([(127, 1000), (0, 100), (127, 1000)])), "too long")

    # ---- brakes
    def test_brake_after_each_pulse(self):
        out = Seq()
        q = self.seq([(40, 20), (70, 20), (0, 30), (127, 20)])   # a run of two steps is one pulse
        self.assertTrue(self.lib.hl_add_brake(ctypes.byref(q), ctypes.byref(out), -100, 6))
        self.assertEqual(steps(out), [(40, 20), (70, 20), BRAKE, (0, 30), (127, 20), BRAKE])
        self.assertTrue(self.lib.hl_add_brake(ctypes.byref(q), ctypes.byref(out), -100, 0))
        self.assertEqual(steps(out), steps(q))                   # brake length 0: no brake at all
        full = self.seq([(127, 10), (0, 30)] * 31 + [(127, 10)])  # 63 steps, 32 pulses: no room
        self.assertFalse(self.lib.hl_add_brake(ctypes.byref(full), ctypes.byref(out), -100, 6))

    # ---- Edit: Update and Reset
    def test_default_tune_plays_the_preset_exactly(self):
        for i, name in enumerate(LAB):
            p = self.lib.hl_preset(i)
            t = self.lib.hl_tune_default(p)
            self.assertTrue(self.lib.hl_tune_is_default(p, ctypes.byref(t)))
            q = self.tuned(p, brake=0)
            self.assertEqual(steps(q), [(s.level, s.ms) for s in p.contents.s[:p.contents.n]], name)

    def test_override_applied_and_reset_restores(self):
        _, p = self.preset("Success")
        q = self.tuned(p, strength=50, tempo=200, brake=1)
        self.assertEqual(steps(q), [(35, 50), BRAKE, (0, 120), (64, 70), BRAKE])
        t = self.lib.hl_tune_default(p)
        t.strength = 50
        self.assertFalse(self.lib.hl_tune_is_default(p, ctypes.byref(t)))   # shows "Edited"
        reset = self.lib.hl_tune_default(p)
        self.assertEqual(steps(self.tuned(p, reset.strength, reset.tempo, reset.brake)),
                         [(70, 25), (0, 60), (127, 35)])

    def test_scaled_presets_stay_safe(self):
        for i, name in enumerate(LAB):
            p = self.lib.hl_preset(i)
            for st in (0, 1, 100, 150):
                for tempo in (50, 100, 200):
                    for br in (0, 1):
                        q = self.tuned(p, st, tempo, br)
                        self.assertIsNone(self.check(q), (name, st, tempo, br))
                        self.assertLessEqual(max(l for l, _ in steps(q)), 127)
                        self.assertLessEqual(self.lib.hl_seq_ms(ctypes.byref(q)), 2000)
        _, stop = self.preset("Stop")
        self.assertEqual(steps(self.tuned(stop, 150, 200)), [(127, 180)])   # 150 % clamps at 127
        _, click = self.preset("UI (every tap)")
        self.assertEqual(steps(self.tuned(click, 100, 50, 0)), [(104, 4)])   # never under its own 4 ms

    def test_silent_toggle_plays_the_tuned_switch(self):
        src = (FW / "haptic.c").read_text()
        task = src[src.index("static void haptic_task"):]
        self.assertIn("id == HAPTIC_SILENT_ON", task)
        self.assertIn("haptic_lab_seq(HL_SILENT, &q);", task)
        self.assertIn('nvs_get_blob(h, "hl_tune"', src)                  # the override survives a restart
        self.assertIn("hl_tune_default(p);   // NULL: Reset", src)
        lab = (FW / "haptic_lab.c").read_text()
        self.assertIn("haptic_lab_set_tune(s_item, reset ? NULL : &s_edit);", lab)

    # ---- Make your own
    def build(self, **kw):
        m = Make(**{"strength": 100, "len": 30, "gap": 80, "repeats": 3, "brake": 0, "shape": 0, "sharp": 50, **kw})
        q = Seq()
        r = self.lib.hl_make_build(ctypes.byref(m), ctypes.byref(q))
        cap = ctypes.create_string_buffer(64)
        self.lib.hl_make_caption(ctypes.byref(m), r, cap, 64)
        return r, steps(q), cap.value.decode()

    def test_make_repeats_and_gap(self):
        r, q, cap = self.build(strength=80)
        self.assertEqual((r, q), (3, [(102, 30), (0, 80), (102, 30), (0, 80), (102, 30)]))
        self.assertEqual(cap, "3 \u00d7 30 ms, 80 ms apart")
        r, q, cap = self.build(repeats=1, len=120)
        self.assertEqual((q, cap), ([(127, 120)], "1 \u00d7 120 ms"))
        r, q, _ = self.build(brake=1, repeats=2)
        self.assertEqual(q, [(127, 30), BRAKE, (0, 80), (127, 30), BRAKE])

    def test_make_shapes(self):
        _, q, _ = self.build(repeats=1, len=100, shape=1)          # fade in: 5 steps of 20 ms, rising
        self.assertEqual([ms for _, ms in q], [20] * 5)
        self.assertEqual([l for l, _ in q], sorted(l for l, _ in q))
        self.assertEqual(q[-1][0], 127)
        _, q, _ = self.build(repeats=1, len=110, shape=2)          # fade out: the last step takes the rest
        self.assertEqual([ms for _, ms in q], [20, 20, 20, 20, 30])
        self.assertEqual(q[0][0], 127)
        self.assertEqual([l for l, _ in q], sorted((l for l, _ in q), reverse=True))

    def test_make_never_past_the_limits(self):
        for ln in (10, 25, 100, 500):
            for gap in (30, 400):
                for rep in (1, 6):
                    for shape in (0, 1, 2):
                        for brake in (0, 1):
                            m = Make(0, ln, gap, rep, brake, shape)
                            q = Seq()
                            r = self.lib.hl_make_build(ctypes.byref(m), ctypes.byref(q))
                            self.assertIsNone(self.check(q), (ln, gap, rep, shape, brake))
                            self.assertTrue(1 <= r <= rep)
        r, _, cap = self.build(len=500, gap=400, repeats=6)        # 6 x 500 ms can't fit in 2 s
        self.assertEqual(r, 2)
        self.assertTrue(cap.startswith("2 \u00d7 500 ms"))

    # ---- the log
    def test_log_line(self):
        buf = ctypes.create_string_buffer(256)
        q = self.seq([(110, 20), (0, 60), (110, 20), BRAKE])
        self.lib.hl_log_line(buf, 256, b"2026-12-16 18:30:02", b"Double tap", ctypes.byref(q), 80, b"up")
        self.assertEqual(buf.value.decode(), "2026-12-16 18:30:02\tDouble tap\t110/20 0/60 110/20 -100/6\t80%\tup\n")
        small = ctypes.create_string_buffer(16)                    # never runs past the buffer
        self.lib.hl_log_line(small, 16, b"2026-12-16 18:30:02", b"x", ctypes.byref(q), 80, b"up")
        self.assertLess(len(small.value), 16)


class Dot(ctypes.Structure):
    _fields_ = [("x", ctypes.c_int16), ("w", ctypes.c_int16), ("opa", ctypes.c_uint8)]


class HapticDots(unittest.TestCase):
    """Morse-style glyph (owner, 16 Dec 6:26 PM): merged pulses, dot or pill, fixed gaps, brightness."""
    setUpClass = classmethod(HapticLab.setUpClass.__func__)
    tearDownClass = classmethod(HapticLab.tearDownClass.__func__)
    seq = HapticLab.seq

    def dots(self, pairs, big=False):
        L = self.lib
        st = ctypes.c_void_p.in_dll(L, "HL_DOTS_BIG" if big else "HL_DOTS_CARD")
        L.hl_dots.argtypes = [ctypes.POINTER(Seq), ctypes.c_void_p, ctypes.POINTER(Dot), ctypes.c_int,
                              ctypes.POINTER(ctypes.c_int)]
        out, w = (Dot * 32)(), ctypes.c_int()
        addr = ctypes.addressof(st)
        n = L.hl_dots(ctypes.byref(self.seq(pairs)), addr, out, 32, ctypes.byref(w))
        return [(d.x, d.w, d.opa) for d in out[:n]], w.value

    def test_merge_runs(self):
        purr = self.lib.hl_preset(self.lib.hl_preset_find(b"Purr on")).contents
        pairs = [(purr.s[i].level, purr.s[i].ms) for i in range(purr.n)]
        d, _ = self.dots(pairs)
        self.assertEqual(len(d), 1)                         # Purr is one pill
        self.assertEqual(d[0][2], round(255 * (0.35 + 0.65 * max(l for l, _ in pairs) / 127)))
        d, _ = self.dots([(127, 25), (-100, 6), (0, 70), (127, 25), (-100, 6)])
        self.assertEqual(len(d), 2)                         # a brake is part of its pulse, no mark

    def test_sizes(self):
        d, w = self.dots([(127, 30)])
        self.assertEqual((d, w), ([(0, 14, 255)], 14))     # 30 ms or less: a 14 px dot
        d, _ = self.dots([(127, 130)])
        self.assertEqual(d[0][1], 14 + 30)                  # longer: D + (ms - 30) x 0.3
        d, _ = self.dots([(127, 500)])
        self.assertEqual(d[0][1], 90)                       # capped
        d, _ = self.dots([(127, 130)], big=True)
        self.assertEqual(d[0][1], 22 + 50)
        d, _ = self.dots([(127, 2000)], big=True)
        self.assertEqual(d[0][1], 220)
        d, _ = self.dots([(127, 10)], big=True)
        self.assertEqual(d[0][1], 22)

    def test_gaps_and_brightness(self):
        d, w = self.dots([(127, 20), (0, 60), (0, 40), (0, 250)])  # trailing pauses add nothing
        self.assertEqual(w, 14)
        d, w = self.dots([(127, 20), (0, 299), (40, 20), (0, 300), (127, 20)])
        self.assertEqual([x for x, _, _ in d], [0, 14 + 8, 14 + 8 + 14 + 24])
        self.assertEqual(d[1][2], round(255 * (0.35 + 0.65 * 40 / 127)))
        d, w = self.dots([(127, 20), (0, 60), (127, 20)], big=True)
        self.assertEqual([x for x, _, _ in d], [0, 22 + 12])

    def test_heartbeat_fits_a_card(self):
        hb = self.lib.hl_preset(self.lib.hl_preset_find(b"Heartbeat")).contents
        _, w = self.dots([(hb.s[i].level, hb.s[i].ms) for i in range(hb.n)])
        self.assertEqual(w, 14 + 8 + 14 + 24 + 14 + 8 + 14)
        src = (FW / "haptic_lab.c").read_text()
        self.assertIn("#define WAVE_MAX_W 150", src)
        self.assertIn("#define C_DOT_ON   0xB48CFF", src)
        self.assertNotIn("WAVE_MS", src)


class HapticLabApp(unittest.TestCase):
    def test_in_settings_and_built(self):   # owner, 21 Dec 12:53 PM: out of the drawer, into Settings
        nav = (FW / "nav.c").read_text()
        self.assertNotIn("icon_tile(TILE_HAPTICS", nav)
        self.assertIn('"Haptics"', nav[nav.index("lv_obj_t *pg = s_mpage[MP_HOME] = m_page();"):nav.index("pg = s_mpage[MP_GENERAL] = m_page();")])
        cm = (FW / "CMakeLists.txt").read_text()
        for f in ("haptic_lab.c", "haptic_lab_logic.c", "icon_haptics.c"):
            self.assertIn(f'"{f}"', cm)

    def test_back_slides_out_to_the_right(self):
        lab = (FW / "haptic_lab.c").read_text()
        nav = (FW / "nav.c").read_text()
        self.assertIn("#define SLIDE_MS   250", lab)
        self.assertIn("lv_anim_set_path_cb(&a, lv_anim_path_ease_out);", lab)
        self.assertIn("case PG_EDIT: return PG_FEEL;", lab)
        self.assertIn("else show_dir(p, -1);", lab)
        self.assertIn("show_dir(PG_FEEL, 1);", lab)              # forward mirrors it
        back = nav[nav.index("void nav_hlab_to_settings(void)"):]
        back = back[:back.index("\n}\n")]
        self.assertIn("hlab_slide(s_settings, s_hlab, 0, 466);", back)   # Haptics slides off over Settings
        self.assertIn("#define HLAB_SLIDE_MS 250", nav)
        self.assertNotIn("go(s_apps", back)

    def test_crisp_stop_is_the_chips(self):
        src = (FW / "haptic.c").read_text()
        play = src[src.index("static void play_seq"):]
        play = play[:play.index("\n}\n")]
        self.assertIn("reverse = true;", play)   # 17 Dec 11:31 AM: always our reverse pulse, never the chip's rapid stop
        self.assertNotIn("DA_CFG1_RAPID_STOP", play)
        self.assertIn("wr(DA_TOP_CFG1, base);   // at rest", play)
        self.assertIn("if (level < 0 && reverse)", src)              # reverse drive only off resonance
        self.assertIn("#define DA_CFG1_RAPID_STOP 0x02", (FW / "haptic_logic.h").read_text())

    def test_taps_rebuild_after_their_event(self):
        lab = (FW / "haptic_lab.c").read_text()
        d = lab[lab.index("static void show_dir(int page, int dir)\n{"):]
        d = d[:d.index("\n}\n")]
        self.assertIn("lv_async_call(show_async, NULL);", d)   # never deletes the tapped button inside its callback
        self.assertNotIn("lv_obj_clean", d)

    def test_back_chevron_and_swipe(self):
        lab = (FW / "haptic_lab.c").read_text()
        self.assertIn("ui_back_button(h, &inter_bold_28, 0xF2F2F2, t, back_cb, NULL, NULL);", lab)   # >= 64 px, shared
        self.assertIn("LV_DIR_RIGHT) hlab_back();", lab)
        self.assertIn("if (p < 0) nav_hlab_to_settings();", lab)             # Haptics' home goes back to Settings

    def test_shared_libraries_untouched(self):
        # ui_card / ui_press / ui_drag belong to General Firmware: the lab only calls them
        lab = (FW / "haptic_lab.c").read_text()
        self.assertIn("ui_card_create(", lab)
        self.assertIn("ui_press_add(", lab)

    def test_idle_minute_closes_it(self):
        # it is a panel (s_panel) like every app, so the one-minute idle return closes it
        nav = (FW / "nav.c").read_text()
        self.assertIn("go(s_hlab, LV_SCR_LOAD_ANIM_NONE);", nav)
        self.assertIn("else if (s_panel) go(s_home, LV_SCR_LOAD_ANIM_NONE);", nav)


class TapClickNeverCutsARow(unittest.TestCase):
    """16 Dec 10:21 PM, the test tap Click came back with: a model of the buzz queue (a newer item cuts
    the one playing) runs every Haptics row with taps landing on every 5 ms of it; each row must still play
    its own step list from start to end. Buttons in the Haptics app buzz too since 20 Dec 7:01 PM; what
    plays a pattern there carries UI_PRESS_OWN_HAPTIC (test_click_buzz.py)."""
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "lab.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "haptic_lab_logic.c"),
                        str(FW / "haptic_logic.c")], check=True)
        cls.lib = L = ctypes.CDLL(str(so))
        L.haptic_tap_ok.argtypes = [ctypes.c_int, ctypes.c_longlong, ctypes.c_longlong]
        L.hl_preset_count.restype = ctypes.c_int

    def play(self, ms, tap_every=5):
        """ms: the row's length. Returns (played_ms, cut): the row starts at 0, taps arrive throughout."""
        last = -10**9
        for t in range(0, ms + 1, tap_every):
            busy = t < ms
            if self.lib.haptic_tap_ok(busy, t * 1000, last):
                last = t * 1000
                return t, busy   # a Click got queued at t: it would cut the row if the row was busy
        return ms, False

    def test_every_row_whole(self):
        n = self.lib.hl_preset_count()
        self.assertGreaterEqual(n, 10)
        for i in range(n):
            for ms in (4, 120, 600):
                _, cut = self.play(ms)
                self.assertFalse(cut, (i, ms))

    def test_tap_plays_when_quiet_and_once_per_80ms(self):
        ok = self.lib.haptic_tap_ok
        self.assertTrue(ok(0, 100000, 0))
        self.assertFalse(ok(1, 100000, 0))       # a buzz playing or queued
        self.assertFalse(ok(0, 50000, 0))        # one Click per tap


if __name__ == "__main__":
    unittest.main()


class ChipFeatures(unittest.TestCase):
    """The four DA7280 features the owner asked for on 16 Dec 6:39 PM: resonance kept, waveform
    memory, Sharpness, and why amplitude PID stays off."""
    setUpClass = classmethod(HapticLab.setUpClass.__func__)
    tearDownClass = classmethod(HapticLab.tearDownClass.__func__)
    preset = HapticLab.preset
    tuned = HapticLab.tuned

    def seq(self, st, sharp=0):
        q = Seq(len(st), sharp)
        for i, (lv, ms) in enumerate(st):
            q.s[i] = LStep(lv, ms)
        return q

    def test_sharpness_maps_to_hz(self):
        f = self.lib.hl_sharp_hz
        self.assertEqual(f(0, 170), 170)      # the middle is resonance
        self.assertEqual(f(-50, 170), 120)
        self.assertEqual(f(50, 170), 260)
        self.assertEqual(f(-25, 170), 145)
        self.assertEqual(f(99, 170), 260)     # clamped
        self.assertEqual(f(50, 190), 260)
        for o in range(-50, 51):
            self.assertTrue(25 <= f(o, 165) <= 300)   # datasheet 5.7.5: wideband 25-300 Hz with BEMF sense on

    def test_sharpness_rides_with_tune_and_make(self):
        i, p = self.preset("UI (every tap)")
        t = self.lib.hl_tune_default(p)
        self.assertEqual(t.sharp, 50)
        q = Seq()
        self.lib.hl_tune_apply(p, ctypes.byref(t), ctypes.byref(q))
        self.assertEqual(q.sharp, 0)
        t.sharp = 90
        self.assertFalse(self.lib.hl_tune_is_default(p, ctypes.byref(t)))
        self.lib.hl_tune_apply(p, ctypes.byref(t), ctypes.byref(q))
        self.assertEqual(q.sharp, 40)
        t.brake = 1
        self.lib.hl_tune_apply(p, ctypes.byref(t), ctypes.byref(q))
        self.assertEqual(q.sharp, 40)          # the brake copy keeps it
        m = Make(100, 30, 80, 2, 0, 0, 10)
        self.lib.hl_make_build(ctypes.byref(m), ctypes.byref(q))
        self.assertEqual(q.sharp, -40)
        self.assertEqual(ctypes.sizeof(Seq), 2 + 64 * 4)   # sharp sits in what was padding
        self.assertEqual(ctypes.sizeof(Make), 10)          # so old "hl_mine" blobs keep their size

    def test_snippet_bytes(self):
        b = (ctypes.c_uint8 * 100)()
        n = self.lib.hl_wm_snippet(ctypes.byref(self.seq([(127, 10), (-100, 6)])), b, 100)
        self.assertEqual(list(b[:n]), [0x17])               # step to 7, 2 timebases; brake left to the chip
        n = self.lib.hl_wm_snippet(ctypes.byref(self.seq([(60, 50), (0, 100), (127, 20)])), b, 100)
        # 60 -> 3 for 9 timebases (8 + 1), silence 18 (8 + 8 + 2), 7 for 4
        self.assertEqual(list(b[:n]), [0x73, 0x03, 0x70, 0x70, 0x10, 0x37])
        self.assertEqual(self.lib.hl_wm_ms(ctypes.byref(self.seq([(127, 10)]))), 11)
        n = self.lib.hl_wm_snippet(ctypes.byref(self.seq([(1, 5)])), b, 100)
        self.assertEqual(list(b[:n]), [0x01])                # a pulse never rounds to silence

    def build(self, seqs, base=0x84):
        arr = (Seq * len(seqs))(*seqs)
        mem = (ctypes.c_uint8 * 100)()
        ids = (ctypes.c_int8 * len(seqs))()
        used = self.lib.hl_wm_build(arr, len(seqs), base, mem, ids)
        return used, list(mem), list(ids)

    def decode(self, mem, base=0x84):
        """reads the memory back the way the datasheet (5.8) says the chip does"""
        ns, nq = mem[0], mem[1]
        ends = [e - base for e in mem[2:2 + ns + nq]]
        start, snips = 2 + ns + nq, []
        for e in ends[:ns]:
            snips.append(mem[start:e + 1])
            start = e + 1
        seqs = []
        for e in ends[ns:]:
            fr, j = mem[start:e + 1], 0
            out = []
            while j < len(fr):
                b1 = fr[j]
                self.assertEqual(b1 & 0x80, 0)          # byte 1: COMMAND_TYPE 0
                sid, j = b1 & 7, j + 1
                if j < len(fr) and fr[j] & 0x80:
                    sid |= (fr[j] & 1) << 3
                    j += 1
                self.assertEqual(b1 >> 3 & 3, 0)        # 5.44 ms timebase
                self.assertEqual(b1 >> 5 & 3, 0)        # 0 dB
                out.append(sid)
            seqs.append(out)
            start = e + 1
        return snips, seqs

    def test_memory_round_trip(self):
        seqs = []
        for n in LAB:
            i, p = self.preset(n)
            seqs.append(self.tuned(p))
        used, mem, ids = self.build(seqs)
        self.assertLessEqual(used, 100)
        snips, sq = self.decode(mem)
        self.assertEqual(mem[0], len(snips))
        stored = [k for k in ids if k >= 0]
        self.assertEqual(stored, list(range(len(stored))))
        self.assertGreaterEqual(len(stored), 5)
        self.assertEqual(ids[0], 0)                      # the Silent switch is always in
        self.assertEqual(ids[1], 1)                      # and Click
        for i, k in enumerate(ids):
            if k < 0:
                continue
            self.assertEqual(sq[k], [k + 1])             # sequence k plays snippet k + 1 once
            b = (ctypes.c_uint8 * 100)()
            n = self.lib.hl_wm_snippet(ctypes.byref(seqs[i]), b, 100)
            self.assertEqual(snips[k], list(b[:n]), LAB[i])
            # the stored version lasts what the step list does, to a timebase per pulse or pause
            want = sum(ms for lv, ms in steps(seqs[i]) if lv >= 0)
            self.assertLessEqual(abs(self.lib.hl_wm_ms(ctypes.byref(seqs[i])) - want), 6 * len(b[:n]), LAB[i])
        # pointers are register addresses: the first snippet ends at base + header
        self.assertEqual(mem[2], 0x84 + 2 + 2 * mem[0] + len(snips[0]) - 1)

    def test_memory_drops_what_does_not_fit(self):
        long = self.seq([(127, 20), (0, 40)] * 30)           # 60 bytes
        used, mem, ids = self.build([long, long, self.seq([(127, 10)])])
        self.assertEqual(ids, [0, -1, 1])
        self.assertLessEqual(used, 100)

    def test_hash_sees_sharpness_and_steps(self):
        h = lambda q: self.lib.hl_seq_hash(ctypes.byref(q))
        a = self.seq([(127, 10)])
        self.assertEqual(h(a), h(self.seq([(127, 10)])))
        self.assertNotEqual(h(a), h(self.seq([(127, 10)], sharp=5)))
        self.assertNotEqual(h(a), h(self.seq([(127, 11)])))

    def test_firmware_wiring(self):
        c = (FW / "haptic.c").read_text()
        h = (FW / "haptic_logic.h").read_text()
        self.assertIn("#define DA_CFG1_TRACKING 0x0E", h)
        self.assertIn("#define DA_TOP_CFG2_VAL  0x11", h)       # MEM_DATA_SIGNED with acceleration off
        self.assertIn("wide ? (base & ~(DA_CFG1_TRACKING | DA_CFG1_ACCEL))", c)   # off resonance: no tracking or rapid stop
        self.assertIn("if (wide) set_per(s_res_per);", c)        # and back to resonance after
        self.assertIn("RES_LO_HZ 150", c)
        self.assertIn("RES_HI_HZ 190", c)
        self.assertIn('nvs_set_u16(n, "lra_per2"', c)
        self.assertIn("if (s_strength != 100 || q->sharp || !(s_chip & HAPTIC_CHIP_MEMORY)", c)   # memory only plays the exact preset
        self.assertIn("s_wm_n = -1;", c)                         # a memory fault turns it off
        self.assertIn('"hl_tune2"', c)
        lab = (FW / "haptic_lab.c").read_text()
        self.assertIn('"hl_mine2"', lab)
        self.assertEqual(lab.count("sharp_slider(pg,"), 2)        # Edit and Make your own
        self.assertIn("Amplitude PID stays off", h)

    def test_chip_features_section(self):
        lab = (FW / "haptic_lab.c").read_text()
        c = (FW / "haptic.c").read_text()
        for name in ("Resonance", "Steady strength", "Play from chip memory", "Frequency tracking", "Sharpness"):
            self.assertIn(f'"{name}"', lab)
        self.assertIn("case PG_SET: build_settings(s_page[page]); break;", lab)
        self.assertIn("#define HAPTIC_CHIP_DEFAULT (HAPTIC_CHIP_TRACKING | HAPTIC_CHIP_KICK | HAPTIC_CHIP_CLICK)",
                      (FW / "haptic.h").read_text())          # PID off; kick start on (7:09 PM): cfg1 at rest 0x1C
        self.assertIn('nvs_set_u8(n, "hl_chip2"', c)
        self.assertIn("wr(DA_TOP_CFG1, cfg);", c)              # a switch change lands on the next buzz
        self.assertNotIn("DA_CFG1_RAPID_STOP)", c)              # no chip rapid stop at all (17 Dec 11:31 AM)

