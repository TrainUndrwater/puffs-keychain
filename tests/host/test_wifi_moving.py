"""27 Dec: docked in a far room at -78..-80 dBm on AP A, Puffs was carried near the other access point and a
talk press at -82 dBm took 4.2 s and was never heard: roaming only looked when idle, settled and weak for a minute,
at most every 10 min. Now (the design): while the accelerometer says Puffs is being carried (a steady walk, not a
tap or a turn in the hand), a look every 30 s when weaker than -67 dBm, and one more 30 s after the walk stops; never
in a call, a recording or an upload. Each look is logged with its result."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
S = 1000


class Carry(ctypes.Structure):
    _fields_ = [("last_step", ctypes.c_int64), ("run", ctypes.c_int), ("in_jolt", ctypes.c_bool),
                ("carried", ctypes.c_bool), ("ended", ctypes.c_int64)]


class Mv(ctypes.Structure):
    _fields_ = [("last_look", ctypes.c_int64), ("after_done", ctypes.c_int64)]


class Heard(ctypes.Structure):
    _fields_ = [("rssi", ctypes.c_int8), ("ch", ctypes.c_uint8), ("at", ctypes.c_int64)]


def build(src, name):
    so = Path(tempfile.mkdtemp()) / name
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so)] + [str(FW / f) for f in src], check=True)
    return ctypes.CDLL(str(so))


class Carried(unittest.TestCase):
    """carried vs a tap vs a turn in the hand, from |a| at the raise burst's 50 Hz"""

    @classmethod
    def setUpClass(cls):
        cls.L = build(["motion_carry_logic.c"], "carry.so")
        cls.L.carry_sample.argtypes = [ctypes.POINTER(Carry), ctypes.c_int, ctypes.c_int64]
        cls.L.carry_now.argtypes = [ctypes.POINTER(Carry), ctypes.c_int64]
        cls.L.carry_now.restype = ctypes.c_bool

    def feed(self, c, mags, t0=100 * S):
        for i, m in enumerate(mags):
            self.L.carry_sample(ctypes.byref(c), int(m), t0 + i * 20)
        return t0 + len(mags) * 20

    @staticmethod
    def walk(seconds, step_ms=550, jolt=350):
        out = []
        for i in range(seconds * 50):
            ph = (i * 20) % step_ms
            out.append(1000 + (jolt if ph < 60 else (-jolt // 3 if ph < 140 else 20)))   # heel strike, rebound, calm
        return out

    def test_a_steady_walk_is_carried(self):
        c = Carry()
        end = self.feed(c, self.walk(4))
        self.assertTrue(self.L.carry_now(ctypes.byref(c), end))

    def test_not_after_one_or_two_steps(self):
        c = Carry()
        end = self.feed(c, self.walk(1))   # ~2 steps: picked up and set down
        self.assertFalse(self.L.carry_now(ctypes.byref(c), end))

    def test_a_tap_is_not_carried(self):
        c = Carry()
        tap = [1000] * 20 + [2500, 400, 1600, 800, 1200] + [1000] * 100   # one sharp ring
        end = self.feed(c, tap)
        self.assertFalse(self.L.carry_now(ctypes.byref(c), end))
        self.assertEqual(c.run, 1)

    def test_a_double_tap_is_not_carried(self):
        c = Carry()
        end = self.feed(c, [1000] * 10 + [2200, 600] + [1000] * 10 + [2200, 600] + [1000] * 100)
        self.assertFalse(self.L.carry_now(ctypes.byref(c), end))

    def test_turned_in_the_hand_is_not_carried(self):
        # gravity changes direction, |a| barely moves (a little wobble, one bump as it's caught)
        c = Carry()
        turn = [1000 + (40 if i % 7 < 3 else -30) for i in range(150)] + [1180] + [1000] * 100
        end = self.feed(c, turn)
        self.assertFalse(self.L.carry_now(ctypes.byref(c), end))

    def test_walk_ends_after_a_quiet_spell(self):
        c = Carry()
        end = self.feed(c, self.walk(4))
        self.assertTrue(self.L.carry_now(ctypes.byref(c), end + 1000))
        self.assertFalse(self.L.carry_now(ctypes.byref(c), end + 3000))
        self.assertGreater(c.ended, 0)
        self.assertLessEqual(c.ended, end + 3000)

    def test_slow_steps_with_long_pauses_never_add_up(self):
        c = Carry()
        mags = []
        for _ in range(8):   # a jolt every 2 s: handling, not walking
            mags += [1400] + [1000] * 99
        end = self.feed(c, mags)
        self.assertFalse(self.L.carry_now(ctypes.byref(c), end))


class MovingLook(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        L = build(["wifi_roam_logic.c"], "roammv.so")
        L.roam_moving_look.argtypes = [ctypes.POINTER(Mv), ctypes.c_bool, ctypes.c_int64, ctypes.c_int, ctypes.c_int64,
                                       ctypes.c_bool, ctypes.c_bool]
        L.roam_moving_look.restype = ctypes.c_int
        L.roam_note_due.argtypes = [ctypes.POINTER(ctypes.c_int64), ctypes.c_int64]
        L.roam_note_due.restype = ctypes.c_bool
        L.roam_look_name.restype = ctypes.c_char_p
        L.roam_heard_best.argtypes = [ctypes.POINTER(Heard), ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int64]
        L.roam_heard_channels.argtypes = [ctypes.POINTER(Heard), ctypes.c_int]
        L.roam_heard_channels.restype = ctypes.c_uint16
        L.roam_pick.argtypes = [ctypes.POINTER(ctypes.c_int8), ctypes.POINTER(ctypes.c_bool), ctypes.c_int, ctypes.c_int]
        cls.L = L

    def mv(self, m, carried, end, rssi, t, idle=True, busy=None):
        # busy: the after-stop look's own busy (a call, a recording, a music search); by default the same as not idle
        return self.L.roam_moving_look(ctypes.byref(m), carried, end, rssi, t, idle, (not idle) if busy is None else busy)

    def run_walk(self, m, t0, t1, rssi=-80, idle=True, step=5 * S):
        """roam_tick every 5 s while carried: the times a look started"""
        return [t for t in range(t0, t1, step) if self.mv(m, True, 0, rssi, t, idle)]

    def test_every_5_s_while_carried_and_once_after(self):
        m = Mv()
        t0 = 600 * S
        looks = self.run_walk(m, t0, t0 + 95 * S)
        self.assertEqual([t - t0 for t in looks], list(range(0, 95 * S, 5 * S)))
        stop = t0 + 97 * S
        after = [t for t in range(stop, stop + 120 * S, 5 * S) if self.mv(m, False, stop, -80, t)]
        self.assertEqual(len(after), 1)
        self.assertEqual(after[0] - stop, 5 * S)
        self.assertEqual(self.mv(m, False, stop, -80, stop + 600 * S), 2 * 0)   # only once per walk

    def test_kinds(self):
        m = Mv()
        self.assertEqual(self.mv(m, True, 0, -80, 600 * S), 1)            # LOOK_MOVING
        self.assertEqual(self.mv(m, False, 610 * S, -80, 641 * S), 2)     # LOOK_AFTER_MOVING
        self.assertEqual(self.L.roam_look_name(1), b"moving")
        self.assertEqual(self.L.roam_look_name(2), b"after moving")
        self.assertEqual(self.L.roam_look_name(10), b"before call")
        self.assertEqual(self.L.roam_look_name(11), b"after 0-word call")

    def test_only_below_minus_67(self):
        m = Mv()
        self.assertEqual(self.run_walk(m, 600 * S, 700 * S, rssi=-67), [])
        self.assertEqual(self.run_walk(m, 600 * S, 700 * S, rssi=-60), [])
        self.assertEqual(self.run_walk(m, 600 * S, 700 * S, rssi=0), [])       # not joined
        self.assertNotEqual(self.run_walk(Mv(), 600 * S, 700 * S, rssi=-68), [])
        m = Mv()   # 28 Dec: put down at -60 (not weak) still gets its after-look; only better than -50 skips it
        self.assertEqual(self.mv(m, False, 600 * S, -60, 631 * S), 2)
        m = Mv()
        self.assertEqual(self.mv(m, False, 600 * S, -48, 631 * S), 0)
        self.assertEqual(self.mv(m, False, 600 * S, -80, 700 * S), 0)   # and it doesn't come back later
        self.assertEqual(self.mv(Mv(), False, 600 * S, -50, 631 * S), 2)
        self.assertEqual(self.mv(Mv(), False, 600 * S, 0, 631 * S), 0)   # not joined

    def test_not_docked_or_still(self):
        self.assertEqual(self.mv(Mv(), False, 0, -85, 600 * S), 0)   # never carried: the routine look only

    def test_never_busy(self):
        # a call, a recording, an upload, an install: idle is false, no look at all
        m = Mv()
        self.assertEqual(self.run_walk(m, 600 * S, 700 * S, idle=False), [])
        stop = 700 * S
        self.assertEqual(self.mv(m, False, stop, -80, stop + 31 * S, idle=False), 0)   # after-look waits for the call
        self.assertEqual(self.mv(m, False, stop, -80, stop + 90 * S), 2)               # then looks
        m = Mv()
        self.assertEqual(self.mv(m, False, stop, -80, stop + 31 * S, idle=False), 0)
        self.assertEqual(self.mv(m, False, stop, -80, stop + 301 * S, idle=False), 0)  # 5 min busy: let go
        self.assertEqual(self.mv(m, False, stop, -80, stop + 400 * S), 0)

    def test_not_in_the_first_minute(self):
        self.assertEqual(self.mv(Mv(), True, 0, -85, 30 * S), 0)

    def test_a_new_walk_gets_its_own_after_look(self):
        m = Mv()
        self.assertEqual(self.mv(m, False, 600 * S, -80, 640 * S), 2)
        self.assertEqual(self.mv(m, True, 0, -80, 700 * S), 1)
        self.assertEqual(self.mv(m, False, 710 * S, -80, 745 * S), 2)

    def pick(self, rs, cur, cur_rssi):
        a = (ctypes.c_int8 * len(rs))(*rs)
        b = (ctypes.c_bool * len(rs))(*[i == cur for i in range(len(rs))])
        return self.L.roam_pick(a, b, len(rs), cur_rssi)

    def test_carried_upstairs_mid_weak_switches(self):
        # docked at -79 on A (B -86 heard downstairs); carried upstairs: A falls to -82, B rises to -58
        m = Mv()
        t = 900 * S
        self.assertEqual(self.mv(m, True, 0, -79, t), 1)
        self.assertEqual(self.pick([-79, -86], 0, -79), -1)          # downstairs: none better, stays
        self.assertEqual(self.mv(m, True, 0, -82, t + 30 * S), 1)    # 30 s later, upstairs
        self.assertEqual(self.pick([-82, -58], 0, -82), 1)           # B: move

    def test_none_better_stays_and_says_so_rarely(self):
        last = ctypes.c_int64(0)
        m = Mv()
        notes = 0
        for t in range(600 * S, 900 * S, 5 * S):   # five minutes of walking with nothing better
            if self.mv(m, True, 0, -80, t):
                self.assertEqual(self.pick([-80, -84], 0, -80), -1)
                notes += self.L.roam_note_due(ctypes.byref(last), t)
        self.assertEqual(notes, 3)   # 60 looks, the "none better" line every 2 min

    def test_ping_pong_between_two_equal_aps(self):
        # in the middle between A and B, both swinging -74..-80: never moves (8 dB), so no flapping
        import itertools
        moves = 0
        for a, b in itertools.product(range(-80, -73), repeat=2):
            moves += self.pick([a, b], 0, a) >= 0
            moves += self.pick([a, b], 1, b) >= 0
        self.assertEqual(moves, 0)
        # after a move to B (8 dB better), going back to A needs A 8 dB over B again: one move, not two
        self.assertEqual(self.pick([-80, -72], 0, -80), 1)
        self.assertEqual(self.pick([-80, -72], 1, -72), -1)
        self.assertEqual(self.pick([-75, -72], 1, -72), -1)

    def test_heard_table(self):
        h = (Heard * 3)(Heard(-82, 1, 900 * S), Heard(-60, 6, 890 * S), Heard(-50, 11, 100 * S))
        self.assertEqual(self.L.roam_heard_best(h, 3, 0, -82, 900 * S), 1)    # C is old news (> 60 s)
        self.assertEqual(self.L.roam_heard_best(h, 3, 1, -60, 900 * S), -1)
        self.assertEqual(self.L.roam_heard_channels(h, 3), (1 << 1) | (1 << 6) | (1 << 11))
        h[1].rssi = -75
        self.assertEqual(self.L.roam_heard_best(h, 3, 0, -82, 900 * S), -1)   # 7 dB: stay

    def test_wired(self):
        s = (FW / "sync.c").read_text()
        tick = s[s.index("static void roam_tick"):s.index("static void roam_before_upload")]
        self.assertIn("bool carried = motion_carried(&carry_end);", tick)
        self.assertIn("roam_moving_look(&s_mv, carried, carry_end, avg, now, idle && !hold, after_busy || hold)", tick)
        self.assertIn("bool idle = !audio_note_active() && !talk_busy() && !live_busy()", tick)   # never recording/call
        self.assertIn("!uploading();", tick)
        self.assertLess(tick.index("roam_moving_look("), tick.index("roam_should_look("))
        look = s[s.index("static void roam_look_line"):s.index("static void roam_tick")]
        self.assertIn("roam_look_text(line, sizeof(line), roam_look_name(s_look_kind), s_look_rssi, s_look_avg", look)
        self.assertIn('"wifi: look (%s) at %d dBm (avg %d), %s, %d scan%s %d ms, %d ms, result: %s"',
                      (FW / "wifi_roam_logic.c").read_text())
        self.assertNotIn("MACSTR", look)
        done = s[s.index("if (s_roam_scanning) {   // the weak-signal look"):]
        self.assertIn('"stayed AP %c"', done)
        self.assertIn('"moved AP %c\\u2192%c"', done)
        self.assertIn("roam_note_due(&s_none_note, now)", done)
        self.assertIn("joining the strongest again", s)   # a move that fails: back by signal, said
        m = (FW / "motion.c").read_text()
        burst = m[m.index("static void burst"):m.index("static void motion_task")]
        self.assertIn("carry_sample(&s_carry, (int)(mag * 1000.0f)", burst)   # the raise burst's own samples
        self.assertEqual(m.count("read_accel(g)"), 6)                       # no new sensor reads (the sixth: Force's, only while it is open)
        self.assertIn('"motion_carry_logic.c"', (FW / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
