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
        self.assertEqual(d[0x13], 0x10)                         # LRA, no tracking/accel/rapid stop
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
        self.assertIn("reply[256]", (FW / "sync.c").read_text())   # "haptic info" fits


if __name__ == "__main__":
    unittest.main()
