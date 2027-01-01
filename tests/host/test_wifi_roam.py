"""24 Dec: Puffs in a far room next to one access point sat at -80 to -90 dBm on another (a call's request to the
Mac came in cut short). The plain join (fast scan) took the first access point heard and never moved. Now: the
strongest at the join, the last strong channel first after a nap, a move to one 8 dB better when the signal stays
weak for a minute while idle, never in the first minute or before a new build is marked good, and the plain join
again if the new one fails twice."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class Roam(ctypes.Structure):
    _fields_ = [("weak_since", ctypes.c_int64), ("last_look", ctypes.c_int64)]


class WifiRoam(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "roam.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "wifi_roam_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.roam_should_look.argtypes = [ctypes.POINTER(Roam), ctypes.c_int, ctypes.c_int64, ctypes.c_bool, ctypes.c_bool]
        cls.L.roam_should_look.restype = ctypes.c_bool
        cls.L.roam_pick.argtypes = [ctypes.POINTER(ctypes.c_int8), ctypes.POINTER(ctypes.c_bool), ctypes.c_int, ctypes.c_int]
        cls.L.roam_label.restype = ctypes.c_char
        cls.L.roam_upload_active.argtypes = [ctypes.c_int, ctypes.c_int64, ctypes.c_int64]
        cls.L.roam_upload_active.restype = ctypes.c_bool
        cls.L.roam_look_before_upload.argtypes = [ctypes.POINTER(Roam), ctypes.c_bool, ctypes.c_int, ctypes.c_int64,
                                                  ctypes.c_bool, ctypes.c_bool]
        cls.L.roam_look_before_upload.restype = ctypes.c_bool

    def test_join_kind(self):
        k = self.L.roam_join_kind
        self.assertEqual(k(0, 0, 0), 2)        # nothing known: every channel, strongest
        self.assertEqual(k(-62, 6, 0), 1)      # strong last time: its channel first
        self.assertEqual(k(-80, 6, 0), 2)      # weak last time: every channel
        self.assertEqual(k(-62, 0, 0), 2)
        self.assertEqual(k(-62, 6, 2), 0)      # the new join failed twice: today's plain join
        self.assertEqual(k(0, 0, 2), 0)

    def look(self, r, rssi, t, idle=True, settled=True):
        return self.L.roam_should_look(ctypes.byref(r), rssi, t, idle, settled)

    def test_look_only_after_a_weak_idle_minute(self):
        r = Roam()
        t = 120000
        self.assertFalse(self.look(r, -85, t))
        self.assertFalse(self.look(r, -85, t + 59000))
        self.assertTrue(self.look(r, -85, t + 60000))
        self.assertFalse(self.look(r, -85, t + 65000))            # one look per 10 min
        self.assertTrue(self.look(r, -85, t + 60000 + 600000))
        r = Roam()
        self.look(r, -85, t)
        self.assertFalse(self.look(r, -70, t + 30000))           # strong again: the minute starts over
        self.assertFalse(self.look(r, -85, t + 61000))
        self.assertFalse(self.look(r, -85, t + 122000, idle=False))   # a call, a clip, a drawing, an update: never
        self.assertTrue(self.look(r, -85, t + 123000))

    def test_never_in_the_first_minute_or_before_marked_good(self):
        r = Roam()
        self.look(r, -88, 1000)
        self.assertFalse(self.look(r, -88, 59999))
        r = Roam()
        self.look(r, -88, 100000)
        self.assertFalse(self.look(r, -88, 170000, settled=False))
        self.assertTrue(self.look(r, -88, 171000))
        self.assertFalse(Roam() and self.look(Roam(), 0, 500000))   # not connected

    def test_steady_weak_spot_one_look_per_10_min(self):
        # 27 Dec: Puffs sits still and the signal swings on its own: a steady weak spot never looks more often
        r = Roam()
        t = 120000
        looks = [s for s in range(0, 1200000, 5000) if self.look(r, -76 - (s // 5000) % 4, t + s)]   # -76..-79: at -80 and worse it looks every 2 minutes (test_roam_poor)
        self.assertEqual(looks, [60000, 660000])

    def upl(self, open_, last, now):
        return self.L.roam_upload_active(open_, last, now)

    def test_upload_is_busy_until_commit_or_quiet(self):
        self.assertFalse(self.upl(0, 0, 500000))                 # none since the commit
        self.assertTrue(self.upl(1, 0, 500000))                  # a PUT in progress
        self.assertTrue(self.upl(0, 495000, 500000))             # between PUTs
        self.assertFalse(self.upl(0, 490000, 500000))            # no PUT for 10 s: done
        r = Roam()
        t = 120000
        self.look(r, -85, t)
        busy = self.upl(1, t + 60000, t + 60000)
        self.assertTrue(busy)
        self.assertFalse(self.look(r, -85, t + 60000, idle=not busy))   # weak a minute, but uploading: no look
        self.assertTrue(self.look(r, -85, t + 75000, idle=not self.upl(0, t + 64000, t + 75000)))

    def test_look_before_an_upload_on_a_weak_signal(self):
        lb = lambda r, active, rssi, t, idle=True, settled=True: self.L.roam_look_before_upload(
            ctypes.byref(r), active, rssi, t, idle, settled)
        r = Roam()
        t = 300000
        self.look(r, -85, t)
        self.assertTrue(self.look(r, -85, t + 60000))            # a look just now
        self.assertFalse(self.look(r, -85, t + 120000))          # inside the 10-min gap: no routine look
        self.assertTrue(lb(r, False, -85, t + 120000))            # but the first PUT on a weak signal looks anyway
        self.assertEqual(r.last_look, t + 120000)
        self.assertFalse(lb(Roam(), False, -60, t))               # good signal: straight on
        self.assertFalse(lb(Roam(), False, -75, t))
        self.assertFalse(lb(Roam(), True, -85, t))                # not the first PUT of the set
        self.assertFalse(lb(Roam(), False, 0, t))                 # not connected
        self.assertFalse(lb(Roam(), False, -85, t, idle=False))   # a call or a drawing: never
        self.assertFalse(lb(Roam(), False, -85, t, settled=False))
        self.assertFalse(lb(Roam(), False, -85, 30000))           # first minute
        self.assertTrue(lb(Roam(), False, -85, t))                # no weak minute needed

    def test_upload_wired_into_sync(self):
        s = (FW / "sync.c").read_text()
        tick = s[s.index("static void roam_tick"):s.index("static void roam_before_upload")]
        self.assertIn("!draw_busy() && !ota_pulling() && !uploading() && !sonos_find_busy();", tick)   # an upload is busy: no look
        put = s[s.index("static esp_err_t h_sprite_put"):s.index("static esp_err_t h_wake_put")]
        self.assertLess(put.index("roam_before_upload(!uploading());"), put.index("s_upload_open++;"))
        self.assertLess(put.index("s_upload_open++;"), put.index("stash_write(fd, in, have, buf, cap)"))   # (27 Dec: held per stash)
        self.assertEqual(put.count("s_upload_open++"), put.count("s_upload_open--"))
        self.assertIn("if (!s_upload_open) s_upload_ms = 0;", s[s.index("static esp_err_t h_sprite_commit"):])
        pre = s[s.index("static void roam_before_upload"):s.index("static void home_scan_tick")]
        self.assertIn("ROAM_UPLOAD_WAIT_MS * 1000LL", pre)       # the PUT waits a few seconds at most
        self.assertIn("vTaskDelay(", pre)
        done = s[s.index("if (s_roam_scanning) {   // the weak-signal look"):]
        self.assertLess(done.index("uploading() && !s_roam_pre_upload) {"), done.index("move_to(best, cur.rssi);"))
        mv = s[s.index("noinline)) move_to("):]
        self.assertLess(mv.index("roam_guard_moved(&s_rguard);"), mv.index("esp_wifi_disconnect();"))

    def pick(self, rs, cur, cur_rssi):
        a = (ctypes.c_int8 * len(rs))(*rs)
        b = (ctypes.c_bool * len(rs))(*[i == cur for i in range(len(rs))])
        return self.L.roam_pick(a, b, len(rs), cur_rssi)

    def test_move_only_8_db_better(self):
        self.assertEqual(self.pick([-88, -60, -75], 0, -88), 1)
        self.assertEqual(self.pick([-80, -73], 0, -80), -1)    # 7 dB: stay
        self.assertEqual(self.pick([-80, -72], 0, -80), 1)
        self.assertEqual(self.pick([-80], 0, -80), -1)         # only the one we're on

    def test_labels_not_addresses(self):
        seen = (ctypes.c_uint8 * 6 * 6)()
        n = ctypes.c_int(0)
        a, b = bytes([1, 2, 3, 4, 5, 6]), bytes([9, 9, 9, 9, 9, 9])
        lab = lambda x: self.L.roam_label(x, seen, ctypes.byref(n), 6)
        self.assertEqual((lab(a), lab(b), lab(a)), (b"A", b"B", b"A"))

    def test_wired_into_sync(self):
        s = (FW / "sync.c").read_text()
        self.assertIn("wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;", s)
        self.assertIn("wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;", s)
        self.assertIn("s_join = n || s_roam_off ? JOIN_PLAIN : roam_join_kind(", s)   # the away network as before
        self.assertIn("!talk_busy() && !live_busy() && !camplay_busy() && !draw_busy() && !ota_pulling()", s)
        self.assertIn("bool settled = !ota_settling();", s)
        self.assertIn("roam_should_look(&s_roam, avg, now, idle, settled)", s)
        self.assertIn('"wifi: the strongest-first join failed twice: the plain join"', s)
        self.assertNotIn("MACSTR", s[s.index("static void roam_tick"):])      # no addresses in the log
        self.assertNotIn("11KV", (FW.parent / "sdkconfig.defaults").read_text())   # 802.11k/v left out (memory)
        self.assertIn('"wifi_roam_logic.c"', (FW / "CMakeLists.txt").read_text())


class Guard(ctypes.Structure):
    _fields_ = [("down_ms", ctypes.c_int32), ("armed", ctypes.c_bool)]


class RoamSelfOff(unittest.TestCase):
    """26 Dec: after a move, the connection lost and every join after it failing for 10 minutes (Wi-Fi on), roaming
    turns itself off until the next install."""

    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "roamg.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "wifi_roam_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.roam_guard_up.argtypes = [ctypes.POINTER(Guard), ctypes.c_bool]
        cls.L.roam_guard_tick.argtypes = [ctypes.POINTER(Guard), ctypes.c_int, ctypes.c_bool, ctypes.c_bool]
        cls.L.roam_guard_tick.restype = ctypes.c_bool
        cls.L.roam_off_this_build.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p]
        cls.L.roam_off_this_build.restype = ctypes.c_bool

    def run_down(self, g, ms, wifi_on=True):
        fired = 0
        for _ in range(ms // 5000):
            fired += self.L.roam_guard_tick(ctypes.byref(g), 5000, wifi_on, False)
        return fired

    def test_never_without_a_move(self):
        g = Guard()
        self.assertEqual(self.run_down(g, 3600000), 0)

    def test_lost_after_a_move_10_min_off_once(self):
        g = Guard()
        self.L.roam_guard_moved(ctypes.byref(g))
        self.L.roam_guard_up(ctypes.byref(g), True)              # joined the chosen access point
        self.assertFalse(self.L.roam_guard_tick(ctypes.byref(g), 5000, True, True))   # fine for a while
        self.assertEqual(self.run_down(g, 595000), 0)
        self.assertEqual(self.run_down(g, 5000), 1)               # 10 minutes with no join
        self.assertEqual(self.run_down(g, 3600000), 0)            # once

    def test_a_join_that_works_clears_it(self):
        g = Guard()
        self.L.roam_guard_moved(ctypes.byref(g))
        self.run_down(g, 500000)
        self.L.roam_guard_up(ctypes.byref(g), False)              # the plain (or strongest) join worked
        self.assertEqual(self.run_down(g, 3600000), 0)

    def test_wifi_switched_off_doesnt_count(self):
        g = Guard()
        self.L.roam_guard_moved(ctypes.byref(g))
        self.assertEqual(self.run_down(g, 3600000, wifi_on=False), 0)
        self.assertEqual(self.run_down(g, 600000), 1)

    def test_until_the_next_install(self):
        elf = bytes(range(32))
        other = bytes([9]) + elf[1:]
        self.assertTrue(self.L.roam_off_this_build(elf[:8], 8, elf))
        self.assertFalse(self.L.roam_off_this_build(elf[:8], 8, other))   # a new build: roaming back on
        self.assertFalse(self.L.roam_off_this_build(elf[:8], 7, elf))
        self.assertFalse(self.L.roam_off_this_build(None, 0, elf))

    def test_wired_into_sync(self):
        s = (FW / "sync.c").read_text()
        tick = s[s.index("static void roam_tick"):s.index("static void home_scan_tick")]
        self.assertIn("roam_guard_tick(&s_rguard, 5000, s_enabled, s_connected)", tick)
        self.assertIn('nvs_set_blob(h, "roam_off", esp_app_get_description()->app_elf_sha256, ROAM_OFF_ID)', tick)
        self.assertIn("use_log(", tick)
        self.assertIn("if (s_roam_off || !s_enabled", tick)                 # no more moves
        self.assertIn("roam_guard_moved(&s_rguard);", s)
        self.assertIn("roam_guard_up(&s_rguard, s_roam_bssid);", s)
        init = s[s.index("esp_err_t sync_init(void)"):]
        self.assertLess(init.index("roam_off_this_build("), init.index("use_net(s_last_net);"))
        self.assertIn('nvs_erase_key(h, "roam_off")', init)


if __name__ == "__main__":
    unittest.main()
