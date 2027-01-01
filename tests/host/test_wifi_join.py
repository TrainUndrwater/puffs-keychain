"""27 Dec review: joins stuck to the far access point. Both home access points share channel 6, so the fast join
after a nap (first heard on the last channel) could land on the far one; a refusing strongest wasn't passed over and
its failure never logged; the plain fallback lasted until a reboot. And a look now says what it heard: home's access
points (label, channel, dBm) and the other networks (count, loudest), to tell the router from the antenna."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
PLAIN, FAST, STRONGEST = 0, 1, 2


class Join(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "roamjoin.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "wifi_roam_logic.c")], check=True)
        L = ctypes.CDLL(str(so))
        L.roam_fast_targets.restype = ctypes.c_bool
        L.roam_heard_line.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p, ctypes.POINTER(ctypes.c_uint8),
                                      ctypes.POINTER(ctypes.c_int8), ctypes.c_int, ctypes.c_int, ctypes.c_int]
        cls.L = L

    def test_boot_join_never_a_far_one_when_a_stronger_can_be_joined(self):
        k = self.L.roam_join_kind
        self.assertEqual(k(0, 0, 0), STRONGEST)      # power-on (RTC empty): every channel, strongest first
        self.assertEqual(k(-80, 0, 0), STRONGEST)    # napped weak: strongest first, never the old channel
        self.assertEqual(k(-80, 6, 0), STRONGEST)
        self.assertEqual(k(-62, 6, 0), FAST)         # napped strong: that one (targeted below), not the first heard
        self.assertTrue(self.L.roam_fast_targets(bytes([2, 0, 0, 0, 0, 1])))
        self.assertFalse(self.L.roam_fast_targets(bytes(6)))
        s = (FW / "sync.c").read_text()
        use = s[s.index("static void use_net"):s.index("static bool away_ready")]
        fast = use[use.index("JOIN_FAST_CHANNEL) {"):]
        self.assertIn("if (roam_fast_targets(s_last_bssid)) {", fast)
        self.assertIn("memcpy(wc.sta.bssid, s_last_bssid, 6);", fast)
        self.assertIn("wc.sta.failure_retry_cnt = ROAM_JOIN_RETRIES;", use)   # a refusing one: the next strongest
        self.assertIn("wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;", use)
        self.assertIn("RTC_DATA_ATTR static uint8_t s_last_bssid[6];", s)
        got = s[s.index("IP_EVENT_STA_GOT_IP) {"):]
        self.assertIn("if (s_last_ch) memcpy(s_last_bssid, ap.bssid, 6);", got)
        self.assertIn("else memset(s_last_bssid, 0, 6);", got)          # weak: not targeted next time

    def test_a_failed_fast_join_goes_by_signal(self):
        s = (FW / "sync.c").read_text()
        self.assertIn("if (!was && s_join == JOIN_FAST_CHANNEL) s_last_ch = 0;", s)
        self.assertEqual(self.L.roam_join_kind(-62, 0, 0), STRONGEST)

    def test_plain_fallback_ends_at_the_next_good_join(self):
        self.assertEqual(self.L.roam_join_kind(-62, 6, 2), PLAIN)
        self.assertEqual(self.L.roam_full_fails_after_join(), 0)
        self.assertEqual(self.L.roam_join_kind(-80, 0, self.L.roam_full_fails_after_join()), STRONGEST)
        s = (FW / "sync.c").read_text()
        got = s[s.index("IP_EVENT_STA_GOT_IP) {"):]
        self.assertIn("s_full_fails = roam_full_fails_after_join();", got)
        self.assertNotIn("if (s_join == JOIN_ALL_BY_SIGNAL) s_full_fails = 0;", s)

    def test_join_failures_logged_with_reason_and_label(self):
        s = (FW / "sync.c").read_text()
        ev = s[s.index("WIFI_EVENT_STA_DISCONNECTED) {"):s.index("WIFI_EVENT_SCAN_DONE) {")]
        self.assertIn('"wifi: join failed at AP %c, %d dBm (reason %d, %s join)"', ev)
        self.assertIn("roam_note_due(&join_note,", ev)   # battery.log at most every 2 min, with a count
        self.assertNotIn("MACSTR", ev)

    def line(self, labels, ch, rssi, others, best):
        out = ctypes.create_string_buffer(200)
        k = len(labels)
        self.L.roam_heard_line(out, 200, labels.encode(), (ctypes.c_uint8 * 6)(*ch), (ctypes.c_int8 * 6)(*rssi), k,
                               others, best)
        return out.value.decode()

    def test_heard_line(self):
        self.assertEqual(self.line("AB", [6, 6], [-80, -62], 7, -55),
                         "wifi: heard AP A ch6 -80 dBm, AP B ch6 -62 dBm; 7 other networks, strongest -55 dBm")
        self.assertEqual(self.line("A", [1], [-84], 0, 0), "wifi: heard AP A ch1 -84 dBm; no other networks")
        self.assertEqual(self.line("", [], [], 3, -70), "wifi: heard no home AP; 3 other networks, strongest -70 dBm")
        out = ctypes.create_string_buffer(20)   # never past the end
        self.L.roam_heard_line(out, 20, b"ABCDEF", (ctypes.c_uint8 * 6)(*[6] * 6), (ctypes.c_int8 * 6)(*[-80] * 6), 6, 9, -50)
        self.assertEqual(len(out.value), 19)

    def test_looks_hear_every_network_but_choose_among_home(self):
        s = (FW / "sync.c").read_text()
        start = s[s.index("static bool roam_scan("):s.index("static uint16_t roam_known_chans")]
        self.assertIn("wifi_scan_config_t sc = { .ssid = NULL, .show_hidden = false };", start)
        done = s[s.index("if (s_roam_scanning) {   // the weak-signal look"):]
        self.assertIn("static EXT_RAM_BSS_ATTR wifi_ap_record_t all[20];", done)
        self.assertIn("if (!strcmp((const char *)all[i].ssid, CONFIG_PUFFS_WIFI_SSID)) {", done)
        self.assertIn("roam_heard_line2(s_evt_line, sizeof(s_evt_line), lab, ch, rs, na, k, others, best_other);", done)
        self.assertLess(done.index("roam_heard_line2("), done.index("roam_pick2(s_scan1, s_scan2, ap_n(), ci, avg, still)"))
        self.assertNotIn("ssid);", done[:done.index("roam_pick2(")].replace("all[i].ssid, CONFIG", "").replace("bssid);", ""))  # no names logged (ap_label takes addresses, logs letters)

    def test_country_left_at_its_default(self):
        # IDF's default is "01", channels 1-11 already: nothing set
        self.assertNotIn("esp_wifi_set_country", (FW / "sync.c").read_text())


class Straight(unittest.TestCase):
    """31 Dec: every move and boot took ~3.9 s after its scan, whatever the signal: the chosen access point was joined with the
    every-channel scan still set from the join before, so all channels were gone through once more first"""

    def test_a_chosen_one_is_joined_by_a_fast_scan_from_its_channel(self):
        s = (FW / "sync.c").read_text()
        j = s[s.index("static void join_at("):]
        j = j[:j.index("\n}\n")]
        for line in ("wc.sta.scan_method = WIFI_FAST_SCAN;", "wc.sta.channel = channel;", "wc.sta.bssid_set = true;"):
            self.assertLess(j.index(line), j.index("esp_wifi_set_config("))
        self.assertEqual(s.count("join_at(s_ap_bssid[best], s_heard[best].ch);"), 2)   # the boot's pick and a move
        self.assertEqual(s.count("wc.sta.bssid_set = true;"), 2)                       # join_at, and use_net's own fast join
        self.assertEqual(s.count("WIFI_ALL_CHANNEL_SCAN"), 1)                          # only by signal, none chosen


class SameAddress(unittest.TestCase):
    """31 Dec: no clash check (1 s) when a move within home gets the same address again; a fresh join and the away network keep it"""

    def test_when(self):
        so = Path(tempfile.mkdtemp()) / "same.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "wifi_roam_logic.c")], check=True)
        f = ctypes.CDLL(str(so)).roam_same_address
        f.restype, f.argtypes = ctypes.c_bool, [ctypes.c_bool] + [ctypes.c_uint32] * 4
        self.assertTrue(f(True, 7, 7, 1000, 1400))
        self.assertTrue(f(True, 7, 7, 2**32 - 100, 300))   # the clock wrapped
        self.assertFalse(f(True, 0, 0, 0, 100))            # since the start: none yet
        self.assertFalse(f(True, 7, 8, 1000, 1400))        # another address
        self.assertFalse(f(False, 7, 7, 1000, 1400))       # away
        self.assertFalse(f(True, 7, 7, 1000, 61000))       # gone a while

    def test_wired(self):
        s = (FW / "sync.c").read_text()
        self.assertIn('"-Wl,--wrap=acd_start"', (FW / "CMakeLists.txt").read_text())
        self.assertIn("s_my_addr = s_net == 0 ? e->ip_info.ip.addr : 0;", s)
        self.assertIn("return __real_acd_start(netif, acd, ip);", s)


class Lease(unittest.TestCase):
    """the last DHCP lease kept across restarts, Puffs' own DHCP hostname, the boot join's time in the log"""

    def test_present(self):
        d = (FW.parent / "sdkconfig.defaults").read_text()
        self.assertIn("\nCONFIG_LWIP_DHCP_RESTORE_LAST_IP=y\n", d)
        self.assertIn("\nCONFIG_LWIP_DHCP_DOES_ARP_CHECK=y\n", d)   # a fresh join still asks whether the address is free
        s = (FW / "sync.c").read_text()
        init = s[s.index("esp_err_t sync_init(void)"):]
        self.assertLess(init.index("esp_netif_set_hostname(sta, CONFIG_PUFFS_HOSTNAME);"), init.index("esp_wifi_start()"))
        self.assertLess(init.index("esp_netif_create_default_wifi_sta();"), init.index("esp_netif_set_hostname("))
        ev = s[s.index("static void wifi_event"):]
        self.assertIn("roam_boot_text(s_evt_line, sizeof(s_evt_line), ", ev)   # 28 Dec: the line names AP, dBm, path, scan
        self.assertIn('"wifi: boot join %d ms from Wi-Fi start to IP (%s"', (FW / "wifi_roam_logic.c").read_text())
        self.assertIn("join_t0 = 0;", ev)   # once, at boot


if __name__ == "__main__":
    unittest.main()
