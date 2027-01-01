"""28 Dec roaming tune. (1) Decisions used one RSSI sample: a look logged "at -83 dBm" while the same scan heard the
joined AP at -52. Now the weak gates use the average of the last 3 readings, and each look logs both. (2) A look was a
full scan (~2.8 s): now home's last-heard channels (kept in RTC), active, ~120 ms dwell, a full scan only when that
hears no home AP; the line says which and the scan ms. (3) Candidates came from one scan (one look had the joined AP
26 dB off its neighbours): a switch now needs two consecutive scans. 28 Dec: after every stop the look always
comes (two quick scans averaged, 5 dB is enough there), unless a call, a recording or a music search, or the averaged
signal is better than -50. Tonight: joined to the far AP at -64, the room's AP at -52 after the stop."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
S = 1000
NONE, MOVING, AFTER = 0, 1, 2


class Avg(ctypes.Structure):
    _fields_ = [("s", ctypes.c_int8 * 3), ("n", ctypes.c_uint8), ("i", ctypes.c_uint8)]


class Mv(ctypes.Structure):
    _fields_ = [("last_look", ctypes.c_int64), ("after_done", ctypes.c_int64)]


def lib():
    so = Path(tempfile.mkdtemp()) / "roamtune.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "wifi_roam_logic.c")], check=True)
    L = ctypes.CDLL(str(so))
    L.roam_avg_add.argtypes = [ctypes.POINTER(Avg), ctypes.c_int]
    L.roam_avg_get.argtypes = [ctypes.POINTER(Avg)]
    L.roam_chans_learn.argtypes = [ctypes.c_uint16, ctypes.c_uint16, ctypes.c_bool]
    L.roam_chans_learn.restype = ctypes.c_uint16
    L.roam_pick2.argtypes = [ctypes.POINTER(ctypes.c_int8), ctypes.POINTER(ctypes.c_int8), ctypes.c_int, ctypes.c_int,
                             ctypes.c_int, ctypes.c_bool]
    L.roam_moving_look.argtypes = [ctypes.POINTER(Mv), ctypes.c_bool, ctypes.c_int64, ctypes.c_int, ctypes.c_int64,
                                   ctypes.c_bool, ctypes.c_bool]
    L.roam_look_text.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_int, ctypes.c_int,
                                 ctypes.c_char_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_char_p]
    return L


class RoamTune(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.L = lib()

    def pick(self, s1, s2, cur, avg, still=False):
        a = (ctypes.c_int8 * len(s1))(*s1)
        b = (ctypes.c_int8 * len(s2))(*s2)
        return self.L.roam_pick2(a, b, len(s1), cur, avg, still)

    # (a) the averaged signal
    def test_average_of_the_last_three(self):
        a = Avg()
        add = lambda r: self.L.roam_avg_add(ctypes.byref(a), r)
        self.assertEqual(add(-60), -60)
        self.assertEqual(add(-90), -75)
        self.assertEqual(add(-60), -70)
        self.assertEqual(add(-60), -70)   # the -90 is still one of the last three
        self.assertEqual(add(-60), -60)   # gone now
        self.assertEqual(add(0), 0)       # not joined: forgotten
        self.assertEqual(self.L.roam_avg_get(ctypes.byref(a)), 0)
        self.assertEqual(add(-83), -83)

    def test_one_dip_does_not_trigger_a_moving_look(self):
        # carried at -55..-60 with a single -83 reading: the average stays above -67, no look
        a, m = Avg(), Mv()
        looks = 0
        for i, r in enumerate([-58, -55, -83, -60, -57]):
            avg = self.L.roam_avg_add(ctypes.byref(a), r)
            looks += self.L.roam_moving_look(ctypes.byref(m), True, 0, avg, 600 * S + i * 31 * S, True, False) != NONE
        self.assertEqual(looks, 0)

    # (b) channels
    def test_channels_learned(self):
        c = self.L.roam_chans_learn
        self.assertEqual(c(0, 1 << 6, False), 1 << 6)
        self.assertEqual(c(1 << 6, 1 << 11, False), (1 << 6) | (1 << 11))   # a quick scan only adds
        self.assertEqual(c((1 << 6) | (1 << 11), 1 << 1, True), 1 << 1)     # a full one replaces: the APs moved
        self.assertEqual(c(1 << 6, 0, True), 1 << 6)                         # heard nothing: kept
        self.assertEqual(c(0, 1, False), 0)                                  # bit 0 is no channel

    # (c) two scans
    def test_never_on_a_single_outlier(self):
        # A joined (avg -80); B -60 in one scan, -79 in the next: no move
        self.assertEqual(self.pick([-80, -60], [-80, -79], 0, -80), -1)
        self.assertEqual(self.pick([-80, -60], [-80, 0], 0, -80), -1)        # not heard in the second
        self.assertEqual(self.pick([-80, -60], [-80, -61], 0, -80), 1)       # heard both times: move
        self.assertEqual(self.pick([-80, -60], [-80, -60], 0, -80), 1)       # the first scan repeated: worth a second

    def test_the_bar_is_the_higher_of_average_and_same_scan(self):
        # tonight's log: "at -83" (one reading) while the scan heard the joined AP at -52; B at -60: never a move
        self.assertEqual(self.pick([-52, -60], [-53, -60], 0, -83), -1)
        # the average is the bar when the scans didn't hear the joined one
        self.assertEqual(self.pick([0, -70], [0, -71], 0, -80), 1)
        self.assertEqual(self.pick([0, -70], [0, -71], 0, -77), -1)
        self.assertEqual(self.pick([0, -70], [0, -71], -1, -80), -1)         # joined one unknown: stay
        self.assertEqual(self.pick([0, -70], [0, -71], 0, 0), -1)            # nothing known about it: stay

    def test_still_needs_8_after_a_stop_5(self):
        self.assertEqual(self.pick([-70, -64], [-70, -64], 0, -70), -1)          # 6 dB, a routine look: stay
        self.assertEqual(self.pick([-70, -64], [-70, -64], 0, -70, True), 1)     # 6 dB put down: move
        self.assertEqual(self.pick([-70, -66], [-70, -66], 0, -70, True), -1)    # 4 dB: stay
        # after a stop the two scans are averaged: -60 and -70 make -65, 5 over -70
        self.assertEqual(self.pick([-70, -60], [-70, -70], 0, -70, True), 1)
        self.assertEqual(self.pick([-70, -60], [-70, -71], 0, -70, True), -1)

    def test_tonight_far_ap_then_stop_switches_once(self):
        # joined to the far AP A at -64; put down in the room with AP B at -52. 5 s after the stop: a look (-64 was
        # not weak, which used to mean none), two quick scans averaged, 12 dB better: one switch
        L = self.L
        m, a = Mv(), Avg()
        stop = 900 * S
        for t in range(stop - 20 * S, stop + 5 * S, 5 * S):   # roam_tick: readings every 5 s
            avg = L.roam_avg_add(ctypes.byref(a), -64)
            k = L.roam_moving_look(ctypes.byref(m), False, stop, avg, t, True, False)
            self.assertEqual(k, NONE)
        avg = L.roam_avg_add(ctypes.byref(a), -64)
        self.assertEqual(L.roam_moving_look(ctypes.byref(m), False, stop, avg, stop + 5 * S, True, False), AFTER)
        self.assertEqual(self.pick([-64, -52], [-65, -53], 0, avg, True), 1)   # moves to B
        # on B now (-52; A heard -64): later looks, moving or after the next stops, never go back
        a = Avg()
        for i in range(10):
            avg = L.roam_avg_add(ctypes.byref(a), -52 - (i % 3))
            self.assertEqual(self.pick([-64 + (i % 4), -52], [-63, -53], 1, avg, True), -1)
            self.assertEqual(self.pick([-64 + (i % 4), -52], [-63, -53], 1, avg, False), -1)
        # and the next stop on B at -52 still looks (only better than -50 skips)
        self.assertEqual(L.roam_moving_look(ctypes.byref(m), False, 2000 * S, avg, 2031 * S, True, False), AFTER)

    def test_after_stop_waits_only_for_call_recording_search(self):
        L = self.L
        m = Mv()
        # busy for the other things (an upload, a drawing: idle false) does not hold the after-stop look
        self.assertEqual(L.roam_moving_look(ctypes.byref(m), False, 600 * S, -64, 631 * S, False, False), AFTER)
        m = Mv()
        self.assertEqual(L.roam_moving_look(ctypes.byref(m), False, 600 * S, -64, 631 * S, True, True), NONE)
        self.assertEqual(L.roam_moving_look(ctypes.byref(m), False, 600 * S, -64, 700 * S, True, False), AFTER)
        self.assertEqual(L.roam_moving_look(ctypes.byref(Mv()), False, 600 * S, -49, 631 * S, True, False), NONE)

    def test_at_rest_never_back_and_forth(self):
        """31 Dec: 5 dB is enough at rest, so a move there comes 10 minutes after the last at the soonest"""
        ok, hour = self.L.roam_rest_move_ok, self.L.roam_moves_hour
        ok.argtypes, ok.restype = [ctypes.c_int64, ctypes.c_int64], ctypes.c_bool
        hour.argtypes = [ctypes.POINTER(ctypes.c_int64), ctypes.c_int64]
        self.assertTrue(ok(0, 5 * S))
        ring, moved, count = (ctypes.c_int64 * 24)(), 0, 0
        for t in range(1000 * S, 1000 * S + 7200 * S, 120 * S):      # a look every 2 min, the other one always better
            if ok(moved, t):
                moved, count = t, hour(ring, t)
        self.assertEqual(count, 6)
        self.assertFalse(ok(1000 * S, 1599 * S))
        s = (FW / "sync.c").read_text()
        self.assertIn("!roam_rest_move_ok(s_moved_at, now)", s)
        self.assertIn("s_moved_at = now;", s[s.index("move_to(int best, int rssi)\n{"):])
        self.assertIn("!mv && s_look_kind != LOOK_AFTER_MOVING && !roam_rest_move_ok", s)     # carried, and just put down: as before

    def test_look_line(self):
        buf = ctypes.create_string_buffer(200)
        self.L.roam_look_text(buf, 200, b"after moving", -64, -64, b"channel-only", 2, 290, 310, b"moved AP A\xe2\x86\x92B")
        self.assertEqual(buf.value.decode(), "wifi: look (after moving) at -64 dBm (avg -64), channel-only, 2 scans "
                                             "290 ms, 310 ms, result: moved AP A\u2192B")

    def test_wired(self):
        s = (FW / "sync.c").read_text()
        self.assertIn("RTC_DATA_ATTR static uint16_t s_home_chans;", s)
        scan = s[s.index("static bool roam_scan("):s.index("static uint16_t roam_known_chans")]
        self.assertIn("sc.scan_time.active.max = ROAM_QUICK_DWELL_MS;", scan)
        self.assertIn("sc.channel_bitmap.ghz_2_channels = chans;", scan)
        tick = s[s.index("static void roam_tick"):s.index("static void roam_before_upload")]
        self.assertIn("int avg = roam_avg_add(&s_avg, ap.rssi);", tick)
        self.assertIn("bool after_busy = live_busy() || talk_busy() || audio_note_active() || sonos_find_busy();", tick)
        done = s[s.index("if (s_roam_scanning) {   // the weak-signal look"):]
        done = done[:done.index("move_to(best, cur.rssi);")]
        self.assertIn("s_home_chans = roam_chans_learn(s_home_chans, heard_ch, full);", done)
        self.assertIn("if (s_look_stage == 0 && !full && !k) {", done)   # full only when the quick one heard none
        self.assertIn("bool again = still ? k > 0 : (mv ? roam_pick_moving(s_scan1, s_scan1, ap_n(), ci, cur.rssi, s_moved_at, now) : roam_pick2(s_scan1, s_scan1, ap_n(), ci, avg, false)) >= 0;", done)
        self.assertIn("int best = mv ? roam_pick_moving(s_scan1, s_scan2, ap_n(), ci, cur.rssi, s_moved_at, now) : roam_pick2(s_scan1, s_scan2, ap_n(), ci, avg, still);", done)
        self.assertNotIn("roam_pick(r,", done)
        self.assertNotIn("MACSTR", done)
        self.assertIn("const bool still = !mv;", done)   # the routine look as after a stop: two scans averaged, 5 dB
        self.assertEqual(self.pick([-75, -67], [-76, -69], 0, -76, True), 1)     # 31 Dec: B 8 dB better, then 7
        self.assertEqual(self.pick([-75, -67], [-76, -69], 0, -76, False), -1)
        got = s[s.index("IP_EVENT_STA_GOT_IP"):]
        self.assertIn("roam_avg_add(&s_avg, 0);", got[:3000])
        self.assertIn("bool sonos_find_busy(void)", (FW / "sonos_find.h").read_text())


if __name__ == "__main__":
    unittest.main()
