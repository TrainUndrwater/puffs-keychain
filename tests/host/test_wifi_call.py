"""A talk keeps the access point it started on (31 Dec: a move before the call took 4044 ms and ended it), and the watch on
its link counts only once the call is up."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
S = 1000


def lib():
    so = Path(tempfile.mkdtemp()) / "roamcall.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "wifi_roam_logic.c")], check=True)
    L = ctypes.CDLL(str(so))
    return L


GLUE = r"""
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef int wifi_ps_type_t;
enum { WIFI_PS_NONE, WIFI_PS_MIN_MODEM };
#define LIVE_JOIN_WAIT_MS 8000
#define pdMS_TO_TICKS(ms) (ms)
static atomic_bool s_stop, s_up, s_down, s_closed, s_solo, s_carry, s_mic_shut;
static atomic_llong s_beat_ms;
static int s_tries, s_ms_answer, s_ms_task, s_cpu_mhz, s_ps_was, s_ms_up;
static int64_t s_t0;
static char s_sid[201];
static struct { uint32_t n; int16_t *buf; } s_early = { 16000, 0 };
#define live_early_ms(e) ((int)((e)->n / 16))
static int t_now, t_moving, t_gone, t_back, t_scan, t_opened = -1, t_stopped;
static int64_t now_ms(void) { return t_now; }
static void why(const char *w) { printf("why %s\n", w); }
static bool s_roam_scanning, s_roam_moving;
static void esp_wifi_scan_stop(void) { t_stopped++; }
static void roam_look_line(const char *r) { (void)r; }
static bool sync_connected(void) { return t_now < t_gone || t_now >= t_back; }
static bool sync_enabled(void) { return true; }
static void vTaskDelay(int t) { t_now += t; s_roam_moving = t_now < t_moving; }
static int esp_clk_cpu_freq(void) { return 1; }
static void esp_wifi_get_ps(wifi_ps_type_t *p) { *p = 0; }
static void esp_wifi_set_ps(int p) { (void)p; }
static bool draw_busy(void) { return false; }
static void use_log_keep(const char *f, ...) { (void)f; }
static void talk_link_begin(bool p) { (void)p; }
static void talk_link_end(void) {}
static int64_t s_again_at;
static int s_ms_open, s_ms_offer, s_ms_mac;
static void live_rtc_mic_end(void) {}
static char s_old_sid[201];
static void old_hang_up(void) {}
static void let_go(void) {}
static void unlinked_hang_up(void) {}
static bool run_link(char *sdp, int64_t began) { (void)sdp; (void)began; t_opened = t_now; atomic_store(&s_up, true); return false; }
"""
MAIN = r"""
int main(int c, char **v)
{
    (void)c; s_roam_scanning = atoi(v[1]); t_moving = atoi(v[2]); t_gone = atoi(v[3]); t_back = atoi(v[4]); s_roam_moving = t_moving > 0;
    run_call(0);
    printf("opened %d stopped %d scanning %d kept %u\n", t_opened, t_stopped, s_roam_scanning, s_early.n);
    return 0;
}
"""


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class TalkFirst(unittest.TestCase):
    """run_call and sync_talk_first themselves"""

    @classmethod
    def setUpClass(cls):
        d = Path(tempfile.mkdtemp())
        s, live = (FW / "sync.c").read_text(), (FW / "live.c").read_text()
        (d / "t.c").write_text(GLUE + body(s, "void sync_talk_first(void)\n") + "static bool sync_moving(void) { return s_roam_moving; }\n"
                               + body(live, "static void run_call(char *sdp)\n") + MAIN)
        subprocess.run(["cc", "-o", str(d / "t"), str(d / "t.c")], check=True)
        cls.exe = d / "t"

    def go(self, scan=0, moving=0, gone=99999, back=99999):
        return subprocess.run([str(self.exe), *map(str, (scan, moving, gone, back))], capture_output=True, text=True, check=True).stdout

    def test_a_weak_press_goes_straight_on(self):
        self.assertIn("opened 0 stopped 0", self.go())
        live = (FW / "live.c").read_text()
        self.assertNotIn("sync_before_call", live)
        first = body((FW / "sync.c").read_text(), "void sync_talk_first(void)\n")
        for no in ("esp_wifi_scan_start", "esp_wifi_disconnect", "esp_wifi_set_config"):
            self.assertNotIn(no, first)

    def test_a_look_under_way_is_dropped(self):
        self.assertIn("opened 0 stopped 1 scanning 0", self.go(scan=1))

    def test_a_move_under_way_is_waited_for_and_the_words_kept(self):
        out = self.go(moving=300, gone=100, back=4044)     # 31 Dec: Wi-Fi back 4044 ms on
        at = int(out.split("opened ")[1].split()[0])
        self.assertTrue(4044 <= at < 4150, out)
        self.assertIn("kept 16000", out)
        self.assertNotIn("why", out)
        out = self.go(moving=300, gone=100)                # never back: said after 8 s
        self.assertIn("why Not on Wi-Fi", out)
        self.assertIn("opened -1", out)

    def test_nothing_looks_or_moves_until_it_is_over(self):
        s = (FW / "sync.c").read_text()
        self.assertIn("static bool look_busy(void) { return talk_busy() || live_busy() || audio_note_active() || sonos_find_busy(); }", s)
        done = s[s.index("if (s_roam_scanning) {   // the weak-signal look"):]
        self.assertLess(done.index("if (look_busy() || ota_pulling() || draw_busy() || camplay_busy()) {"), done.index("esp_wifi_scan_get_ap_records("))
        self.assertLess(done.index("if (look_busy() || ota_pulling() || draw_busy() || camplay_busy()) {"), done.index("esp_wifi_disconnect();"))
        tick = s[s.index("static void roam_tick"):s.index("static void roam_before_upload")]
        idle = tick[tick.index("bool idle ="):].split(";")[0]
        for busy in ("audio_note_active()", "talk_busy()", "live_busy()", "camplay_busy()", "draw_busy()", "ota_pulling()", "uploading()", "sonos_find_busy()"):
            self.assertIn("!" + busy, idle)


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
        self.assertEqual(self.link(up=False, rssi=-50), DROPPED)

    def test_not_up_yet_never_ends_it(self):
        for ms in range(0, 8000, 1201):                    # 31 Dec: "dropped at 0 dBm, nothing in for 1201 ms", Wi-Fi was back at 4044
            self.assertEqual(self.link(up=False, rssi=0, rx=ms, talking=False, utt=1), OK_)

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
        self.assertIn("s_send_fail++", r[r.index("static void send_voice("):r.index("static void mic_task")])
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
