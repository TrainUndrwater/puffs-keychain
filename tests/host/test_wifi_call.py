"""27 Dec: carried to another floor, a talk press at -82 dBm on the far access point took 4.2 s to come up and the
model heard 0 words. Now a weak press moves first when that's quick (the last look's answers if under 20 s old, else
a look on home's known channels only); the call opens as before otherwise."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
S = 1000


class Heard(ctypes.Structure):
    _fields_ = [("rssi", ctypes.c_int8), ("ch", ctypes.c_uint8), ("at", ctypes.c_int64)]


def lib():
    so = Path(tempfile.mkdtemp()) / "roamcall.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "wifi_roam_logic.c")], check=True)
    L = ctypes.CDLL(str(so))
    L.roam_call_plan.argtypes = [ctypes.c_int, ctypes.c_int64, ctypes.c_int64, ctypes.c_uint16]
    L.roam_call_switch_ok.argtypes = [ctypes.c_int, ctypes.c_int]
    L.roam_call_switch_ok.restype = ctypes.c_bool
    L.roam_call_wait.argtypes = [ctypes.c_int64, ctypes.c_bool]
    L.roam_heard_best.argtypes = [ctypes.POINTER(Heard), ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int64]
    return L


GO, USE_LAST, LOOK_KNOWN = 0, 1, 2
WAIT, UP, FAILED = 0, 1, 2


class BeforeCall(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.L = lib()

    def test_plan(self):
        p = self.L.roam_call_plan
        ch = (1 << 1) | (1 << 6)
        self.assertEqual(p(-60, 900 * S, 0, ch), GO)              # a good signal: straight on
        self.assertEqual(p(-72, 900 * S, 0, ch), GO)
        self.assertEqual(p(0, 900 * S, 0, ch), GO)                 # not joined: run_call's own check
        self.assertEqual(p(-82, 900 * S, 890 * S, ch), USE_LAST)   # looked 10 s ago: its answers
        self.assertEqual(p(-82, 900 * S, 870 * S, ch), LOOK_KNOWN)   # 30 s old: a look on known channels
        self.assertEqual(p(-82, 900 * S, 0, ch), LOOK_KNOWN)
        self.assertEqual(p(-82, 900 * S, 0, 0), USE_LAST)          # no channel known: no slow full sweep

    def test_switch_only_when_quick(self):
        ok = self.L.roam_call_switch_ok
        self.assertTrue(ok(0, 6))       # last look's answers, its channel known
        self.assertTrue(ok(350, 6))     # a known-channel look in 350 ms
        self.assertTrue(ok(400, 11))
        self.assertFalse(ok(450, 6))    # the look ran long: the move would make it > 1 s, open as now
        self.assertFalse(ok(0, 0))      # no channel: it would need a scan

    def test_wait(self):
        w = self.L.roam_call_wait
        self.assertEqual(w(300, True), UP)
        self.assertEqual(w(300, False), WAIT)
        self.assertEqual(w(3999, False), WAIT)   # the chosen one, or the way back to the strongest
        self.assertEqual(w(4000, False), FAILED)

    def test_upstairs_press_moves_to_the_near_one(self):
        # A (on it) -82 on channel 1, B heard -58 on channel 6 by the carried look 12 s ago
        h = (Heard * 2)(Heard(-82, 1, 888 * S), Heard(-58, 6, 888 * S))
        self.assertEqual(self.L.roam_call_plan(-82, 900 * S, 888 * S, (1 << 1) | (1 << 6)), USE_LAST)
        best = self.L.roam_heard_best(h, 2, 0, -82, 900 * S)
        self.assertEqual(best, 1)
        self.assertTrue(self.L.roam_call_switch_ok(0, h[best].ch))

    def test_none_better_opens_as_before(self):
        h = (Heard * 2)(Heard(-80, 1, 899 * S), Heard(-76, 6, 899 * S))
        self.assertEqual(self.L.roam_heard_best(h, 2, 0, -80, 900 * S), -1)

    def test_wired(self):
        s = (FW / "sync.c").read_text()
        pre = s[s.index("bool sync_before_call(void)"):s.index("static void home_scan_tick")]
        self.assertIn("roam_call_plan(avg, t0, s_roam.last_look, chans)", pre)
        self.assertIn(".channel_bitmap.ghz_2_channels = chans", pre)   # known channels only
        self.assertIn("esp_wifi_scan_start(&sc, true)", pre)
        self.assertIn("roam_call_switch_ok(look_ms, s_heard[best].ch)", pre)
        self.assertIn("wc.sta.bssid_set = true;", pre)
        self.assertIn("wc.sta.channel = s_heard[best].ch;", pre)
        self.assertIn('"wifi: switched before the call AP %c \\u2192 AP %c (%d ms)"', pre)
        self.assertNotIn("MACSTR", pre)
        self.assertIn("if (s_call_scan) return;", s)
        live = (FW / "live.c").read_text()
        run = live[live.index("static void run_call(char *sdp)\n"):]
        self.assertLess(run.index("if (!sync_before_call()) { why(LIVE_WIFI_DROPPED); return; }"),
                        run.index("run_link(sdp, began)"))


OK_, DROPPED, UNHEARD = 0, 1, 2


class InCall(unittest.TestCase):
    """In a call: never a look off-channel; a dead link or words never heard end it with a line within ~5 s"""

    @classmethod
    def setUpClass(cls):
        L = lib()
        L.roam_call_link.argtypes = [ctypes.c_bool, ctypes.c_int, ctypes.c_int64, ctypes.c_bool, ctypes.c_uint, ctypes.c_int,
                                     ctypes.c_uint]
        L.roam_call_unheard.argtypes = [ctypes.c_uint, ctypes.c_uint, ctypes.c_int]
        L.roam_call_unheard.restype = ctypes.c_bool
        cls.L = L

    def link(self, up=True, rssi=-80, rx=200, talking=True, utt=0, quiet=0, turns=0):
        return self.L.roam_call_link(up, rssi, rx, talking, utt, quiet, turns)

    def test_wifi_lost_is_dropped_at_once(self):
        self.assertEqual(self.link(up=False), DROPPED)
        self.assertEqual(self.link(up=False, rssi=-50, talking=False), DROPPED)   # also while it connects

    def test_nothing_in_for_3_s_on_a_weak_signal(self):
        self.assertEqual(self.link(rx=2900), OK_)
        self.assertEqual(self.link(rx=3000), DROPPED)
        self.assertEqual(self.link(rx=3000, rssi=0), DROPPED)      # no signal reading at all
        self.assertEqual(self.link(rx=9000, rssi=-60), OK_)        # a good signal: the Mac's own beat check decides
        self.assertEqual(self.link(rx=9000, talking=False), OK_)   # still connecting: LIVE_CONNECT_MS decides

    def test_dead_link_seen_within_5_s(self):
        # the watch runs every second: the last packet at t, dropped by t + 3 s + 1 s
        seen = next(t for t in range(0, 10000, 1000) if self.link(rx=t) == DROPPED)
        self.assertLessEqual(seen + 1000, 5000)

    def test_spoken_but_never_heard(self):
        self.assertEqual(self.link(utt=1, quiet=5000), OK_)
        self.assertEqual(self.link(utt=1, quiet=6000), UNHEARD)
        self.assertEqual(self.link(utt=1, quiet=6000, turns=1), OK_)        # your words came back
        self.assertEqual(self.link(utt=1, quiet=6000, rssi=-60), OK_)       # a good signal: not the Wi-Fi
        self.assertEqual(self.link(utt=0, quiet=60000), OK_)                # you never spoke

    def test_after_a_0_word_call(self):
        u = self.L.roam_call_unheard
        self.assertTrue(u(2, 0, -82))      # the 27 Dec call: spoke, nothing heard, -82
        self.assertFalse(u(2, 1, -82))
        self.assertFalse(u(0, 0, -82))     # nothing said: an intended start-stop stays quiet
        self.assertFalse(u(2, 0, -65))     # a good signal: not Wi-Fi's fault
        self.assertFalse(u(2, 0, 0))

    def test_wired(self):
        c = (FW / "live_chat.c").read_text()
        tick = c[c.index("void live_chat_tick(void)"):]
        self.assertLess(tick.index("if (!s_on) return;"), tick.index("roam_call_link(sync_connected(), rssi, rx"))
        self.assertIn("live_link_lost(l == LINK_DROPPED ? LIVE_WIFI_DROPPED : LIVE_WIFI_UNHEARD);", tick)
        self.assertIn("roam_call_unheard(e_utt, e_yt + e_pt, sync_rssi_min())", tick)
        self.assertIn("sync_look_soon(ROAM_LOOK_UNHEARD);", tick)
        self.assertLess(tick.index("if (s_you_ended && !s_any) s_why[0] = 0;"), tick.index("roam_call_unheard("))
        self.assertLess(tick.index("roam_call_unheard("), tick.index("bool failed = s_why[0] && !s_any;"))
        self.assertIn("sync_rssi_min_begin();", c[c.index("bool live_chat_press"):c.index("bool live_chat_stop")])
        lg = (FW / "live_logic.h").read_text()
        self.assertIn('"Wi-Fi dropped — try again"', lg)
        self.assertIn('"Wi-Fi was too weak to hear you. Try again"', lg)
        r = (FW / "live_rtc.c").read_text()
        self.assertEqual(r.count("atomic_store(&s_rx_ms, esp_timer_get_time() / 1000);"), 2)   # sound and events
        s = (FW / "sync.c").read_text()
        home = s[s.index("static void home_scan_tick"):]
        self.assertIn("if (live_busy() || talk_busy()) return;", home[:400])   # no off-channel scan in a call
        tick = s[s.index("static void roam_tick"):s.index("static void roam_before_upload")]
        self.assertIn("!talk_busy() && !live_busy()", tick)
        self.assertLess(tick.index("bool idle ="), tick.index("s_look_soon >= 0 && idle"))


PLAIN, FAST, STRONGEST = 0, 1, 2


class LostAfterCall(unittest.TestCase):
    """27 Dec: after the call Puffs stopped reaching the Mac on a weak access point. A loss on a weak signal rejoins
    by signal over every channel (the strongest), not the old access point's channel."""

    @classmethod
    def setUpClass(cls):
        L = lib()
        L.roam_rejoin_by_signal.argtypes = [ctypes.c_bool, ctypes.c_int, ctypes.c_int, ctypes.c_bool, ctypes.c_int]
        L.roam_rejoin_by_signal.restype = ctypes.c_bool
        cls.L = L

    def test_weak_loss_rejoins_the_strongest(self):
        r = self.L.roam_rejoin_by_signal
        self.assertTrue(r(True, -82, FAST, False, 0))      # joined on the old channel first: now every channel
        self.assertTrue(r(True, -78, PLAIN, False, 0))
        self.assertFalse(r(True, -82, STRONGEST, False, 0))   # already by signal
        self.assertFalse(r(True, -60, FAST, False, 0))     # strong when lost: its channel first is right
        self.assertFalse(r(True, 0, FAST, False, 0))       # never read
        self.assertFalse(r(False, -82, FAST, False, 0))    # a join that failed: the old rules
        self.assertFalse(r(True, -82, FAST, True, 0))      # roaming turned itself off
        self.assertFalse(r(True, -82, FAST, False, 2))     # every-channel join failing: the plain one

    def test_the_join_it_picks(self):
        L = self.L
        L.roam_join_kind.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int]
        self.assertEqual(L.roam_join_kind(-82, 0, 0), STRONGEST)   # use_net after s_last_ch = 0

    def test_wired(self):
        s = (FW / "sync.c").read_text()
        ev = s[s.index("static void wifi_event"):]
        lost = ev[ev.index("roam_rejoin_by_signal(was, s_last_rssi, s_join, s_roam_off, s_full_fails)"):]
        self.assertLess(lost.index("s_last_ch = 0;"), lost.index("use_net(0);"))
        self.assertLess(lost.index("use_net(0);"), lost.index("esp_wifi_connect();"))
        self.assertIn('"wifi: lost at AP %c (%d dBm): rejoining the strongest"', lost)


class RtcClosingLine(unittest.TestCase):
    """27 Dec: "mic data never left" vs "sent but unheard": the closing counts reach battery.log, with the weakest signal"""

    def test_wired(self):
        r = (FW / "live_rtc.c").read_text()
        close = r[r.index("void live_rtc_close(void)"):]
        self.assertIn('use_log_keep("live rtc: %lu packets sent, %lu send failed, %lu before connected; %lu in, %lu played, '
                      '%lu bad; weakest %d dBm"', close)
        self.assertIn("sync_rssi_min()", close)
        mic = r[r.index("static void mic_task"):r.index("static bool codecs")]
        self.assertIn("s_unsent++", mic)
        self.assertIn("s_send_fail++", mic)
        self.assertIn("s_sent = s_got = s_send_fail = s_unsent = s_rx = s_bad = 0;", r)

    def test_a_press_while_wifi_joins_waits_in_the_call(self):
        """30 Dec: pressed 2 s after a restart, it went to the Mac as a recording and was lost."""
        press = (FW / "live_chat.c").read_text().split("bool live_chat_press(", 1)[1].split("\n}", 1)[0]
        self.assertIn("(!sync_connected() && !sync_enabled())", press)    # only Wi-Fi turned off goes another way
        c = (FW / "live.c").read_text()
        run = c.split("static void run_call(", 1)[1].split("\n}", 1)[0]
        wait = run.index("LIVE_JOIN_WAIT_MS")
        self.assertIn("!atomic_load(&s_stop)", run[wait:run.index("vTaskDelay", wait)])   # hung up: no more waiting
        self.assertLess(wait, run.index('why("Not on Wi-Fi.'))
        self.assertLess(run.index("began = now_ms();", wait), run.index("run_link("))      # the wait isn't the link's time
        ms = int(c.split("#define LIVE_JOIN_WAIT_MS ", 1)[1].split()[0])
        self.assertGreaterEqual(ms, 7000)
        early = (FW / "live_logic.h").read_text().split("#define LIVE_EARLY_BIG_CAP", 1)[1].split("\n", 1)[0]
        self.assertIn("16000 * 8", early)
        self.assertLessEqual(ms, 8000)                                      # what the kept words' buffer holds


if __name__ == "__main__":
    unittest.main()
