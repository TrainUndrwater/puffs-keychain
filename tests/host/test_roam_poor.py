"""So weak that it hardly works (29 Dec: Puffs stayed on one access point at -82 while another was at -75, and
said "Weak Wi-Fi"): at -80 or worse a look every 2 minutes, not 10, and 5 dB better is enough, still in both scans."""
import ctypes
import unittest

from test_roam_tune import FW, lib
from test_wifi_roam import Roam


I64 = ctypes.c_int64


class Poor(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.L = lib()
        cls.L.roam_should_look.argtypes = [ctypes.POINTER(Roam), ctypes.c_int, ctypes.c_int64, ctypes.c_bool, ctypes.c_bool]
        cls.L.roam_should_look.restype = ctypes.c_bool
        a = ctypes.POINTER(ctypes.c_int8)
        cls.L.roam_bar_db.argtypes = [a, a, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_bool]

    def two(self, f, s1, s2, cur, avg, still=False):
        return f((ctypes.c_int8 * len(s1))(*s1), (ctypes.c_int8 * len(s2))(*s2), len(s1), cur, avg, still)

    def test_who_is_better(self):
        pick = lambda *a: self.two(self.L.roam_pick2, *a)
        self.assertEqual(pick([-75, -82], [-75, -82], 1, -82), 0)     # 3:44 PM
        self.assertEqual(pick([-78, -82], [-78, -82], 1, -82), -1)
        self.assertEqual(pick([-87, -88], [-87, -88], 1, -88), -1)    # both hopeless
        self.assertEqual(pick([-75, -82], [-79, -82], 1, -82), -1)    # in both scans
        self.assertEqual(pick([-77, -82], [-77, -82], 0, -77), -1)    # it doesn't go back
        self.assertEqual(pick([-72, -79], [-72, -79], 1, -79), -1)    # not that weak: 8 dB, as before
        self.assertEqual(pick([-71, -79], [-71, -79], 1, -79), 0)

    def test_the_bar_in_the_log_is_the_one_used(self):
        bar = lambda *a: self.two(self.L.roam_bar_db, *a)
        self.assertEqual(bar([-78, -82], [-78, -82], 1, -82), 5)
        self.assertEqual(bar([-72, -79], [-72, -79], 1, -79), 8)
        self.assertEqual(bar([-72, -79], [-72, -79], 1, -79, True), 5)
        self.assertEqual(bar([-78, -78], [-78, -78], 1, -82), 8)      # the scans heard it louder
        self.assertEqual(bar([0, 0], [0, 0], -1, 0), 8)

    def test_carried_the_strongest_right_now(self):   # 29 Dec; the average still said -78 at -83
        L = self.L
        i8 = lambda v: (ctypes.c_int8 * 2)(*v)
        pick = lambda s1, s2, live: L.roam_pick_moving(i8(s1), i8(s2), 2, 0, live, I64(0), I64(900000))
        self.assertEqual(self.two(L.roam_pick2, [-83, -75], [0, -62], 0, -78), -1)   # what it did
        self.assertEqual(pick([-83, -75], [0, -62], -83), 1)
        self.assertEqual(pick([-52, -70], [-53, -70], -83), -1)    # the scans heard its own louder: no hop
        self.assertEqual(pick([-70, -66], [-70, -66], -70), -1)    # 4 dB
        self.assertEqual(pick([-70, -65], [-70, -65], -70), 1)     # 5

    def test_a_walk_between_two_moves_twice_not_four_times(self):   # 29 Dec
        L = self.L
        i8 = lambda v: (ctypes.c_int8 * 2)(*v)
        walk = [(0, (-73, -57), (0, -59)), (15, (-66, -72), (-66, 0)), (21, (-72, -65), (0, -66)), (31, (-71, -71), (-71, -71)),
                (35, (-65, -83), (-64, 0))]

        def moves(lock):
            cur, moved, out = 0, 0, []
            for t, s1, s2 in walk:
                now = (900 + t) * 1000
                s2 = tuple(b or a for a, b in zip(s1, s2))   # (0: not in the log)
                k = L.roam_pick_moving(i8(s1), i8(s2), 2, cur, s1[cur], I64(moved if lock else 0), I64(now))
                if k >= 0:
                    cur, moved = k, now
                    out.append((t, "AB"[k]))
            return out
        self.assertEqual(moves(False), [(0, "B"), (15, "A"), (21, "B"), (35, "A")])
        self.assertEqual(moves(True), [(0, "B"), (35, "A")])
        pick = lambda s1, s2, live, after: L.roam_pick_moving(i8(s1), i8(s2), 2, 1, live, I64(900000), I64(900000 + after))
        self.assertEqual(pick((-65, -83), (-64, -83), -82, 10000), 0)     # really worse: it goes at once
        self.assertEqual(pick((-66, -73), (-66, -73), -73, 10000), -1)
        self.assertEqual(pick((-66, -73), (-66, -73), -73, 30000), 0)

    def test_no_lock_on_a_dying_one(self):   # 31 Dec: joined 7 s ago, -87 against -76: it stayed, and lost it 10 s later
        i8 = lambda v: (ctypes.c_int8 * 2)(*v)
        at = lambda other, live: self.L.roam_pick_moving(i8((other, 0)), i8((other, 0)), 2, 1, live, I64(893000), I64(900000))
        self.assertEqual([at(-76, -87), at(-84, -87), at(-72, -79)], [0, -1, -1])

    def test_never_under_a_finger_but_a_dying_signal_waits_15_s_at_most(self):
        L = self.L
        L.roam_hold.argtypes = [ctypes.POINTER(I64), ctypes.c_bool, ctypes.c_int, I64]
        L.roam_hold.restype = ctypes.c_bool
        since = I64(0)
        hold = lambda hand, rssi, t: L.roam_hold(ctypes.byref(since), hand, rssi, 900000 + t)
        self.assertFalse(hold(False, -85, 0))
        self.assertEqual([hold(True, -77, t) for t in (0, 20000, 60000)], [True] * 3)
        self.assertEqual([hold(True, -78, t) for t in (0, 5000, 14999, 15000, 20000)], [True, True, True, False, False])
        self.assertFalse(hold(False, -85, 21000))
        self.assertTrue(hold(True, -85, 22000))   # and it starts over
        s = (FW / "sync.c").read_text()
        self.assertIn("nav_sheet_busy() || nav_music_sliding() || ui_meas_busy()", s)
        d = s[s.index("int best = mv ? roam_pick_moving("):]
        self.assertLess(d.index("roam_hold(&since, roam_in_hand(), cur.rssi, now)"), d.index("esp_wifi_disconnect();"))   # again right before the move

    def test_wired_while_carried(self):
        s = (FW / "sync.c").read_text()
        t = s[s.index("static void roam_tick(void *arg)"):s.index("static void roam_before_upload")]
        self.assertLess(t.index("bool carried = motion_carried(&carry_end);"), t.index("if (carried) roam_avg_add(&s_avg, 0);"))
        self.assertLess(t.index("if (carried) roam_avg_add(&s_avg, 0);"), t.index("int avg = roam_avg_add(&s_avg, ap.rssi);"))
        d = s[s.index("if (s_roam_scanning) {   // the weak-signal look"):]
        self.assertEqual(d.count("roam_pick_moving(s_scan1, "), 2)
        self.assertIn('if (s_look_kind == LOOK_MOVING) {', d)
        self.assertIn('roam_look_line("none heard");', d)
        self.assertIn('use_log("wifi: joined AP %c, %d dBm; off %d, joined %d, address %d ms"', s)

    def test_a_loss_says_why_and_a_join_how_long(self):
        s = (FW / "sync.c").read_text()
        ev = s[s.index("static void wifi_event("):]
        off = ev.index('use_log("wifi: off AP %c, %d dBm (reason %d%s)"')
        self.assertLess(off, ev.index("s_connected = false;"))            # only what was joined: failed joins have their own line
        self.assertLess(off, ev.index("s_roam_moving = false;"))
        self.assertIn("id == WIFI_EVENT_STA_CONNECTED) {\n        s_on_at = ", ev)
        mv = s[s.index("roam_guard_moved(&s_rguard);"):]
        self.assertLess(mv.index("let_go_now();"), mv.index("esp_wifi_disconnect();"))

    def looks(self, rssi):
        r = Roam()
        return sum(self.L.roam_should_look(ctypes.byref(r), rssi, (600 + s) * 1000, True, True) for s in range(0, 600, 5))

    def test_how_often(self):
        self.assertEqual([self.looks(x) for x in (-84, -77, -70)], [5, 1, 0])

    def test_never_while_busy(self):
        r = Roam()
        self.assertFalse(any(self.L.roam_should_look(ctypes.byref(r), -84, (600 + s) * 1000, False, True) for s in range(0, 600, 5)))


if __name__ == "__main__":
    unittest.main()
