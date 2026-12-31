"""28 Dec boot join: an install (software reset) restarted Puffs downstairs and it fast-joined the upstairs AP it
remembered in RTC, and the line said only "boot join 3901 ms ... (home)". Now a quick scan of home's channels first,
the strongest home AP joined; the last AP kept only on a quick deep-sleep wake / Wi-Fi restart and within 3 dB of the
best; the boot join line names the AP, its dBm, the path and what the scan heard."""
import ctypes
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
MIN = 60000
FAST_LAST, CHANNEL_SCAN, FULL_SCAN, ALL_CHANNEL = 0, 1, 2, 3


MOVING, AFTER, BOOT = 1, 2, 12


class Aps(ctypes.Structure):
    _fields_ = [("magic", ctypes.c_uint32), ("n", ctypes.c_uint8), ("key", (ctypes.c_uint8 * 5) * 6),
                ("tail", (ctypes.c_uint8 * 4) * 6), ("ntail", ctypes.c_uint8 * 6), ("sum", ctypes.c_uint32)]


def lib():
    so = Path(tempfile.mkdtemp()) / "bootjoin.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "wifi_roam_logic.c")], check=True)
    L = ctypes.CDLL(str(so))
    L.roam_boot_sticky.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_int64]
    L.roam_boot_sticky.restype = ctypes.c_bool
    L.roam_boot_pick.argtypes = [ctypes.POINTER(ctypes.c_int8), ctypes.c_int, ctypes.c_int, ctypes.c_bool,
                                 ctypes.POINTER(ctypes.c_int)]
    L.roam_boot_path_name.restype = ctypes.c_char_p
    L.roam_boot_text.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_int, ctypes.c_char_p, ctypes.c_char,
                                 ctypes.c_int, ctypes.c_int, ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p,
                                 ctypes.POINTER(ctypes.c_uint8), ctypes.POINTER(ctypes.c_int8), ctypes.c_int]
    L.roam_full_wanted.argtypes = [ctypes.POINTER(ctypes.c_int8), ctypes.c_int, ctypes.c_int, ctypes.c_int,
                                   ctypes.c_int64, ctypes.c_int64]
    L.roam_full_wanted.restype = ctypes.c_bool
    L.roam_pick2.argtypes = [ctypes.POINTER(ctypes.c_int8), ctypes.POINTER(ctypes.c_int8), ctypes.c_int, ctypes.c_int,
                             ctypes.c_int, ctypes.c_bool]
    L.roam_chans_learn.argtypes = [ctypes.c_uint16, ctypes.c_uint16, ctypes.c_bool]
    L.roam_chans_learn.restype = ctypes.c_uint16
    L.roam_ap_label.restype = ctypes.c_char
    L.roam_ap_label.argtypes = [ctypes.POINTER(Aps), ctypes.c_char_p, ctypes.POINTER(ctypes.c_int)]
    L.roam_ap_find.argtypes = [ctypes.POINTER(Aps), ctypes.c_char_p]
    L.roam_aps_seal.argtypes = [ctypes.POINTER(Aps)]
    L.roam_aps_ok.argtypes = [ctypes.POINTER(Aps)]
    L.roam_aps_ok.restype = ctypes.c_bool
    L.roam_heard_line2.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p, ctypes.POINTER(ctypes.c_uint8),
                                   ctypes.POINTER(ctypes.c_int8), ctypes.POINTER(ctypes.c_uint8), ctypes.c_int,
                                   ctypes.c_int, ctypes.c_int]
    return L


class BootJoin(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.L = lib()

    def pick(self, rs, last, sticky):
        a = (ctypes.c_int8 * len(rs))(*rs)
        p = ctypes.c_int(-9)
        return self.L.roam_boot_pick(a, len(rs), last, sticky, ctypes.byref(p)), p.value

    def text(self, ms, net, ap, rssi, path, other, scan_ms, heard):
        buf = ctypes.create_string_buffer(200)
        k = len(heard) if heard is not None else 0
        heard = heard or []
        lab = bytes(l for l, _, _ in heard) or b"\0"
        rs = (ctypes.c_int8 * max(1, len(heard)))(*[r for _, _, r in heard] or [0])
        ch = (ctypes.c_uint8 * max(1, len(heard)))(*[c for _, c, _ in heard] or [0])
        self.L.roam_boot_text(buf, 200, ms, net, ap, rssi, path, other, scan_ms, lab, ch, rs, k)
        return buf.value.decode()

    def test_sticky_only_after_a_quick_deep_wake_or_wifi_restart(self):
        s = self.L.roam_boot_sticky
        self.assertFalse(s(True, False, 10 * 1000))    # software reset (install) seconds later: never
        self.assertFalse(s(True, False, -1))           # cold boot
        self.assertTrue(s(True, True, 2 * MIN))        # deep-sleep wake within minutes
        self.assertFalse(s(True, True, 30 * MIN))      # deep sleep long enough to be carried
        self.assertFalse(s(True, True, -1))            # unknown gap
        self.assertTrue(s(False, False, 1 * MIN))      # Wi-Fi off/on within the same boot (a nap)
        self.assertFalse(s(False, False, 10 * MIN))

    def test_tonight_install_downstairs_joins_the_near_ap(self):
        # remembered A (upstairs), downstairs: A -78, B -50. Software reset: not sticky, B.
        self.assertEqual(self.pick([-78, -50], 0, False), (1, CHANNEL_SCAN))
        # even sticky, A is 28 dB under: B
        self.assertEqual(self.pick([-78, -50], 0, True), (1, CHANNEL_SCAN))

    def test_last_kept_only_within_3_db(self):
        self.assertEqual(self.pick([-55, -53], 0, True), (0, FAST_LAST))     # 2 dB under: kept
        self.assertEqual(self.pick([-56, -53], 0, True), (0, FAST_LAST))     # 3 dB: kept
        self.assertEqual(self.pick([-57, -53], 0, True), (1, CHANNEL_SCAN))  # 4 dB: never more than 3 under the best
        self.assertEqual(self.pick([-55, -53], 0, False), (1, CHANNEL_SCAN)) # not sticky: the strongest
        self.assertEqual(self.pick([0, -60], 0, True), (1, CHANNEL_SCAN))    # last not heard

    def test_nothing_heard(self):
        self.assertEqual(self.pick([0, 0], 0, True)[0], -1)
        self.assertEqual(self.pick([], -1, False)[0], -1)

    def test_line_names_ap_dbm_path_and_scan(self):
        t = self.text(1180, b"home", b"B", -50, CHANNEL_SCAN, b"scan-picked", 140, [(ord("A"), 6, -78), (ord("B"), 11, -50)])
        self.assertEqual(t, "wifi: boot join 1180 ms from Wi-Fi start to IP (home, AP B -50 dBm, channel-scan; "
                            "scan 140 ms heard A ch6 -78, B ch11 -50)")
        t = self.text(3901, b"home", b"A", -61, ALL_CHANNEL, b"strongest", 130, None)
        self.assertEqual(t, "wifi: boot join 3901 ms from Wi-Fi start to IP (home, AP A -61 dBm, all-channel)")
        buf = ctypes.create_string_buffer(200)
        self.L.roam_boot_text(buf, 200, 3901, b"home", b"A", -61, ALL_CHANNEL, b"x", 3300, b"\0",
                              (ctypes.c_uint8 * 1)(0), (ctypes.c_int8 * 1)(0), -1)
        self.assertIn("all-channel; scan 3300 ms heard nothing", buf.value.decode())
        t = self.text(2000, b"away network", b"?", 0, -1, b"plain", 0, None)
        self.assertEqual(t, "wifi: boot join 2000 ms from Wi-Fi start to IP (away network, plain)")
        # no addresses or names: only letters and numbers
        self.assertIsNone(re.search(r"[0-9a-f]{2}:[0-9a-f]{2}|\d+\.\d+\.\d+\.\d+", t))

    def test_short_buffer_safe(self):
        buf = ctypes.create_string_buffer(20)
        n = self.L.roam_boot_text(buf, 20, 1, b"home", b"A", -50, 0, b"", 1, b"AB", (ctypes.c_uint8 * 2)(1, 6),
                                  (ctypes.c_int8 * 2)(-1, -2), 2)
        self.assertLess(n, 20)

    def test_feature_present_in_sync(self):
        src = (FW / "sync.c").read_text()
        self.assertIn("boot_scan_start(first)", src)
        self.assertIn("if (s_boot_scanning) { boot_scan_done(); return; }", src)
        self.assertIn("roam_boot_text(", src)


    # --- 28 Dec additions -------------------------------------------------------------------------------------------
    def test_none_better_line_prints_the_threshold_used(self):
        src = (FW / "sync.c").read_text()
        self.assertIn('none %d dB better", a, cur.rssi, k, bar);', src)
        self.assertNotIn('none %d dB better", a, cur.rssi, k, ROAM_BETTER_DB)', src)

    def full(self, s, cur_avg, kind, now=1000 * MIN, last=0):
        a = (ctypes.c_int8 * len(s))(*s)
        return self.L.roam_full_wanted(a, len(s), cur_avg, kind, now, last)

    def test_full_scan_only_when_weak_and_in_its_contexts(self):
        self.assertFalse(self.full([-60, -80], -75, AFTER))   # one strong enough: quick looks only
        self.assertTrue(self.full([-75, -80], -75, AFTER))    # all under -68: full
        self.assertTrue(self.full([0, 0], 0, BOOT))           # nothing heard at boot: full
        self.assertTrue(self.full([-70, 0], 0, BOOT))
        self.assertFalse(self.full([-67, 0], 0, BOOT))
        self.assertFalse(self.full([-75, -80], -75, -1))      # the routine weak look: as before
        self.assertFalse(self.full([-75, -80], -75, 10))      # before a call: never
        # carried: at most once every 3 min
        self.assertTrue(self.full([-75], -75, MOVING, now=100 * MIN, last=0))
        self.assertFalse(self.full([-75], -75, MOVING, now=100 * MIN, last=100 * MIN - 2 * MIN))
        self.assertTrue(self.full([-75], -75, MOVING, now=100 * MIN, last=100 * MIN - 3 * MIN))

    def test_fourth_ap_on_another_channel_found_by_full_scan_and_joined(self):
        # joined to A at -75 on ch6; B, C also on ch6 (known channels: ch6 only); D on ch11 at -60
        known = 1 << 6
        quick = [-75, -82, -80, 0]               # the quick look on ch6 can't hear D
        self.assertTrue(self.full(quick, -75, AFTER))
        self.assertTrue(self.full(quick, -75, MOVING))
        p1 = (ctypes.c_int8 * 4)(-76, -83, -80, -60)   # full pass 1
        p2 = (ctypes.c_int8 * 4)(-75, -81, 0, -61)     # full pass 2 (C's beacon missed)
        for still in (False, True):
            self.assertEqual(self.L.roam_pick2(p1, p2, 4, 0, -75, still), 3)   # the two passes agree: D
        # one pass alone never switches
        z = (ctypes.c_int8 * 4)(-75, 0, 0, 0)
        self.assertEqual(self.L.roam_pick2(p1, z, 4, 0, -75, False), -1)
        # the full passes teach ch11
        self.assertEqual(self.L.roam_chans_learn(known, (1 << 6) | (1 << 11), True), (1 << 6) | (1 << 11))
        src = (FW / "sync.c").read_text()
        self.assertIn("roam_full_wanted(s_scan1, ap_n(), roam_avg_get(&s_avg), s_look_kind, now, s_full_at)", src)
        self.assertIn("s_look_stage = 4;", src)
        self.assertIn("int8_t *ps = s_look_stage == 2 || s_look_stage == 4 ? s_scan2 : s_scan1;", src)
        self.assertIn("roam_full_wanted(s_boot_m, ap_n(), 0, ROAM_LOOK_BOOT, now, 0)", src)

    def test_boot_one_full_pass_then_confirm(self):
        """iram-2: a weak boot did two full passes (~2.2 s each, 8.4 s to an address). Now one full pass, then a
        confirm scan of only the channels it heard home on, merged best-of-two; ~2.5 s."""
        L = self.L
        L.roam_boot_next.argtypes = [ctypes.c_int, ctypes.c_bool, ctypes.c_uint16, ctypes.POINTER(ctypes.c_uint16),
                                     ctypes.POINTER(ctypes.c_int)]
        QUICK, FULL, CONFIRM = 0, 1, 2
        ch, dw = ctypes.c_uint16(0xffff), ctypes.c_int(-1)

        def nxt(stage, weak, full_ch):
            ch.value, dw.value = 0xffff, -1
            return L.roam_boot_next(stage, weak, full_ch, ctypes.byref(ch), ctypes.byref(dw)), ch.value, dw.value
        self.assertEqual(nxt(QUICK, False, 0)[0], -1)                     # strong on the quick scan: join
        self.assertEqual(nxt(QUICK, True, 0), (FULL, 0, 120))             # weak: one full pass, every channel
        both = (1 << 6) | (1 << 11)
        self.assertEqual(nxt(FULL, False, both), (CONFIRM, both, 120))   # then only the channels it heard home on
        self.assertEqual(nxt(FULL, False, 0)[0], -1)                      # heard nothing: the every-channel join
        self.assertEqual(nxt(CONFIRM, True, both)[0], -1)                 # never a second full pass
        # fourth AP on another channel at boot: A, B, C on ch6, D on ch11 at -60 (quick scan on ch6 can't hear it)
        p1 = (ctypes.c_int8 * 4)(-76, -83, -80, -60)    # the full pass
        p2 = (ctypes.c_int8 * 4)(-75, -81, 0, -61)      # the confirm on ch6 + ch11 (C's beacon missed)
        m = (ctypes.c_int8 * 4)()
        L.roam_merge_best(m, p1, p2, 4)
        self.assertEqual(list(m), [-75, -81, -80, -60])
        path = ctypes.c_int(-1)
        self.assertEqual(L.roam_boot_pick(m, 4, -1, False, ctypes.byref(path)), 3)
        src = (FW / "sync.c").read_text()
        done = src[src.index("static void __attribute__((noinline)) boot_scan_done("):src.index("static void wifi_event(")]
        self.assertIn("int next = roam_boot_next(s_boot_stage, weak, s_boot_full_ch, &chans, &dwell);", done)
        self.assertIn("if (boot_scan(chans, dwell)) return;", done)
        self.assertNotIn("boot_scan(0, ROAM_FULL_DWELL_MS)", done)
        self.assertNotIn("s_boot_stage++", done)
        out = ctypes.create_string_buffer(120)
        L.roam_boot_pass_text(out, 120, CONFIRM, 300, b"", None, None, None, 0, 0, 0)
        self.assertTrue(out.value.decode().startswith("wifi: boot scan confirm 300 ms"))

    def test_letters_group_one_aps_addresses(self):
        a = Aps()
        ch = ctypes.c_int()
        lab = lambda b: self.L.roam_ap_label(ctypes.byref(a), bytes(b), ctypes.byref(ch)).decode()
        e1 = [0x10, 0x20, 0x30, 0x40, 0x50, 0x01]
        self.assertEqual(lab(e1), "A"); self.assertEqual(ch.value, 1)
        self.assertEqual(lab(e1), "A"); self.assertEqual(ch.value, 0)
        self.assertEqual(lab(e1[:5] + [0x03]), "A"); self.assertEqual(ch.value, 2)   # same access point, another radio/SSID
        self.assertEqual(lab(e1[:5] + [0x0F]), "A")
        self.assertEqual(a.ntail[0], 3)
        e2 = [0x10, 0x20, 0x30, 0x40, 0x51, 0x01]   # another access point (5th byte differs)
        self.assertEqual(lab(e2), "B")
        self.assertEqual(a.n, 2)
        for i in range(4):
            lab([0x99, i, 0, 0, 0, 0])
        self.assertEqual(lab([0x77, 0, 0, 0, 0, 0]), "?")   # six letters at most
        self.assertEqual(self.L.roam_ap_find(ctypes.byref(a), bytes(e1[:5] + [0x44])), 0)
        self.assertEqual(self.L.roam_ap_find(ctypes.byref(a), bytes([1, 2, 3, 4, 5, 6])), -1)

    def test_letters_kept_sealed(self):
        a = Aps()
        self.assertFalse(self.L.roam_aps_ok(ctypes.byref(a)))   # RTC garbage / zeros: not trusted
        self.L.roam_ap_label(ctypes.byref(a), bytes([1, 2, 3, 4, 5, 6]), None)
        self.L.roam_aps_seal(ctypes.byref(a))
        self.assertTrue(self.L.roam_aps_ok(ctypes.byref(a)))
        b = Aps.from_buffer_copy(bytes(a))   # a restart: the same letters
        self.assertEqual(self.L.roam_ap_label(ctypes.byref(b), bytes([1, 2, 3, 4, 5, 9]), None), b"A")
        a.key[0][0] ^= 1
        self.assertFalse(self.L.roam_aps_ok(ctypes.byref(a)))   # one bit off: not trusted
        src = (FW / "sync.c").read_text()
        self.assertIn("RTC_NOINIT_ATTR static roam_aps_t s_aps_keep;", src)
        self.assertIn('nvs_set_blob(h, "ap_letters", &t, sizeof(t));', src)
        self.assertNotIn("roam_label(", src)

    def test_heard_line_counts_addresses(self):
        out = ctypes.create_string_buffer(200)
        self.L.roam_heard_line2(out, 200, b"AD", (ctypes.c_uint8 * 2)(6, 11), (ctypes.c_int8 * 2)(-75, -60),
                                (ctypes.c_uint8 * 2)(2, 1), 2, 3, -70)
        self.assertEqual(out.value.decode(), "wifi: heard AP A (2 addr) ch6 -75 dBm, AP D ch11 -60 dBm; "
                                             "3 other networks, strongest -70 dBm")


if __name__ == "__main__":
    unittest.main()
