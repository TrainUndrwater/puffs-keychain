"""28 Dec: OpenAI answered 0.7 s after the press, the sound's link never came up, 20 s of nothing and the words lost.
Now that link alone is closed and made once more, the words kept; then as before, well under 20 s in all."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731
GO, AGAIN, FAIL = range(3)


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class Step(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "l.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Werror", "-I", str(FW), "-o", str(so), str(FW / "live_logic.c"), "-lm"], check=True)
        cls.c = ctypes.CDLL(str(so))
        cls.c.live_link_step.argtypes = [ctypes.c_int, ctypes.c_bool, ctypes.c_bool, ctypes.c_bool, ctypes.c_int64, ctypes.c_int64]
        cls.c.live_link_stuck.restype = ctypes.c_char_p

    def step(self, tries=0, up=False, down=False, stop=False, answer=0, press=1000):
        return self.c.live_link_step(tries, up, down, stop, answer, press)

    def test_the_8_51_call(self):
        """answer at 746 ms, looked at every second"""
        t = 746
        while self.step(answer=t - 746, press=t) == GO:
            t += 1000
        self.assertEqual(self.step(answer=t - 746, press=t), AGAIN)
        self.assertLess(t, 7000)
        t += 2000   # closed, a new offer, the Mac's second answer
        a = t
        while self.step(tries=1, answer=t - a, press=t) == GO:
            t += 1000
        self.assertEqual(self.step(tries=1, answer=t - a, press=t), FAIL)
        self.assertLessEqual(t, 15000)

    def test_a_good_call_is_never_cut(self):
        self.assertEqual(self.step(answer=1983, press=4000), GO)   # the slowest of 21 that came up
        self.assertEqual(self.step(up=True, answer=60000, press=61000), GO)
        self.assertEqual(self.step(up=True, down=True, answer=9000, press=9500), GO)   # up and dropped: not this rule's

    def test_only_one_more(self):
        for press in range(0, 30000, 500):
            for answer in (-1, 0, 4999, 5000, 20000):
                for down in (False, True):
                    self.assertNotEqual(self.step(tries=1, down=down, answer=answer, press=press), AGAIN)

    def test_failed_at_once(self):
        self.assertEqual(self.step(down=True, answer=300, press=1200), AGAIN)
        self.assertEqual(self.step(tries=1, down=True, answer=300, press=8000), FAIL)

    def test_hung_up_starts_nothing(self):
        self.assertEqual(self.step(stop=True, answer=9000, press=9500), GO)
        self.assertEqual(self.step(stop=True, down=True, answer=9000, press=9500), GO)

    def test_a_slow_service_is_waited_for(self):
        self.assertEqual(self.step(answer=-1, press=12000), GO)       # no answer yet: LIVE_CONNECT_MS decides, as before
        self.assertEqual(self.step(answer=5000, press=12000), FAIL)   # too late for a second
        self.assertEqual(self.step(tries=1, answer=-1, press=14000), FAIL)

    def test_words_for_the_log(self):
        w = {i: self.c.live_link_stuck(i).decode() for i in range(8)}
        self.assertIn("path", w[4])
        self.assertIn("handshake", w[6])
        self.assertEqual(len({w[0], w[3], w[4], w[5], w[7]}), 5)
        line = f"live link: stuck at {max(w.values(), key=len)}; answer 12345, pairing 12345, paired 12345, handshake 12345, closed 12345 ms, still trying"
        self.assertLess(len(line), int(re.search(r"#define W (\d+)", read("use_log.c")).group(1)))


GLUE = r"""
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int wifi_ps_type_t;
enum { WIFI_PS_NONE, WIFI_PS_MIN_MODEM };
#define LIVE_WIFI_DROPPED "w"
static atomic_bool s_stop, s_up, s_down, s_closed, s_solo, s_carry, s_mic_shut;
static atomic_llong s_beat_ms;
static int s_tries, s_ms_answer, s_ms_task, s_cpu_mhz, s_ps_was, s_ms_up;
static int64_t s_t0;
static char s_sid[201];
static struct { uint32_t n; int16_t *buf; } s_early = { 16000, 0 };
#define live_early_ms(e) ((int)((e)->n / 16))
static int t_opens, t_hangs, t_case, t_saw_down, t_hung_stopped;
static int64_t now_ms(void) { return 100; }
static void why(const char *w) { (void)w; }
static void sync_talk_first(void) {}
static bool sync_moving(void) { return false; }
static bool sync_connected(void) { return true; }
static bool sync_enabled(void) { return true; }
#define LIVE_JOIN_WAIT_MS 8000
#define pdMS_TO_TICKS(ms) (ms)
static void vTaskDelay(int t) { (void)t; }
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
static void let_go(void) { atomic_store(&s_stop, true); }
static void unlinked_hang_up(void) { t_hung_stopped = atomic_load(&s_stop); t_hangs++; s_sid[0] = 0; }
static bool run_link(char *sdp, int64_t began)
{
    (void)sdp; (void)began;
    t_opens++;
    if (atomic_load(&s_down) || s_ms_answer) t_saw_down = 1;
    strcpy(s_sid, t_opens == 1 ? "first" : "second");
    s_ms_answer = 700;
    switch (t_case) {
    case 0: atomic_store(&s_up, true); return false;                           // up at once
    case 1: if (t_opens == 1) { atomic_store(&s_down, true); return true; } atomic_store(&s_up, true); return false;
    case 2: if (t_opens == 1) return true; return false;                       // the second fails too
    case 4: case 5: case 6:   // up, a drop, the link dead: once more inside the talk
        if (t_opens == 1) {
            s_ms_up = 900; s_sid[0] = 0; s_again_at = 100; atomic_store(&s_up, false); atomic_store(&s_down, true);
            if (t_case == 6) { strcpy(s_sid, "first"); atomic_store(&s_stop, true); }   // stopped just then
            return true;
        }
        s_ms_up = 9999; s_ms_answer = 9000; s_sid[0] = 0;
        if (t_case == 4) atomic_store(&s_up, true);
        return false;
    default: atomic_store(&s_stop, true); return true;                         // hung up as the first was closed
    }
}
"""
MAIN = r"""
int main(int c, char **v) { (void)c; t_case = v[1][0] - '0'; run_call(0);
  printf("%d %d %d %d %u %d %d\n", t_opens, t_hangs, t_saw_down, t_hung_stopped, s_early.n, s_ms_up, (int)s_again_at); return 0; }
"""


class Loop(unittest.TestCase):
    """run_call itself, as it is in live.c, against a link that comes up or doesn't"""
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(GLUE + body(read("live.c"), "static void run_call(char *sdp)\n") + MAIN)
        subprocess.run(["cc", "-o", str(d / "t"), str(d / "t.c")], check=True)
        cls.exe = d / "t"

    def go(self, case):
        return [int(x) for x in subprocess.run([str(self.exe), str(case)], capture_output=True, text=True, check=True).stdout.split()]

    def test_up_at_once(self):
        self.assertEqual(self.go(0)[:2], [1, 0])

    def test_second_comes_up_with_a_clean_slate_and_the_words(self):
        opens, hangs, saw, _, kept = self.go(1)[:5]
        self.assertEqual((opens, hangs, saw, kept), (2, 0, 0, 16000))

    def test_second_fails_screen_first_then_its_session_ended(self):
        opens, hangs, saw, stopped = self.go(2)[:4]
        self.assertEqual((opens, hangs, saw, stopped), (2, 1, 0, 1))

    def test_hung_up_no_second_and_the_first_ended(self):
        self.assertEqual(self.go(3)[:2], [1, 1])


    def test_inside_a_talk(self):
        """a clean slate, no third, and the log keeps the press's own times"""
        for case in (4, 5):
            r = self.go(case)
            self.assertEqual((r[0], r[1], r[2], r[5], r[6]), (2, 0, 0, 900, 0), case)

    def test_stopped_before_the_new_link(self):
        r = self.go(6)
        self.assertEqual((r[0], r[1], r[5], r[6]), (1, 1, 900, 0))   # none is opened, the old session is hung up


class Wired(unittest.TestCase):
    def setUp(self):
        self.lv = read("live.c")
        self.link = body(self.lv, "static bool run_link(char *sdp, int64_t began)")

    def test_never_two_at_once(self):
        """the first link's tasks, codecs and buffers go back before the second is opened"""
        self.assertLess(self.link.index("live_rtc_close();"), self.link.rindex("return again;"))
        self.assertEqual(self.link.count("live_rtc_open("), 1)
        self.assertEqual(self.lv.count("live_rtc_open("), 2)   # (the other: callsim's own)
        c = body(read("live_rtc.c"), "void live_rtc_close(void)")
        for need in ("atomic_load(&s_tasks) > (stays ? 1 : 0)", "esp_peer_close(s_peer)", "if (!stays) mic_gone();", "esp_opus_dec_close(s_dec)"):
            self.assertIn(need, c)
        self.assertNotIn("malloc", body(self.lv, "static void run_call(char *sdp)\n"))

    def test_words_kept_and_nothing_on_the_screen(self):
        self.assertIn("if (!again) atomic_store(&s_mic_shut, true);", self.link)
        i = self.link.index("if (link == LIVE_LINK_AGAIN)")
        self.assertTrue(self.link[i:].startswith("if (link == LIVE_LINK_AGAIN) { again = true; break; }"))
        run = body(self.lv, "static void run_call(char *sdp)\n")
        for no in ("s_early.", "s_early_big", "s_state", "s_mic_run"):
            self.assertNotIn("atomic_store(&" + no, run)
        self.assertNotIn("s_early =", run)
        self.assertLess(self.link.index("link_step()"), self.link.index('"The connection to OpenAI dropped.");'))
        w = body(read("live_chat.c"), "static void wave_tick(void)")   # "say that again?" waits for the link
        self.assertLess(w.index("live_state() == LIVE_CONNECTING) s_wv.at = now;"), w.index("live_wave_step("))

    def test_no_session_left_open(self):
        """on the Mac: the new call ends the old one; by itself, or with the Mac gone: hung up with the kept key first"""
        c = body(self.lv, "static bool carry_on(")
        a = c[c.index("if (again) {"):]
        self.assertLess(a.index("hang_up_in(sid, key, HANG_UP_QUICK_MS);"), a.index("return true;"))
        self.assertEqual(len(re.findall(r"unlinked_hang_up\(\);[^\n]*\n\s*again = run_solo\(offer, began\);", self.link)), 3)   # known off, asleep, didn't answer
        self.assertEqual(self.link.count("run_solo(offer, began)"), 3)   # and no way without it
        ok = self.link.index("status != 200")
        self.assertLess(ok, self.link.index("s_sid[0] = 0;"))   # only once the Mac has the new call
        ls = (ROOT / "companion" / "puffs_live_link.py").read_text()
        self.assertLess(ls.index("old, self.now = self.now, session"), ls.index("old.stop()"))
        self.assertLess(ls.index("old.stop()"), ls.index("session.start(offer)"))

    def test_which_step(self):
        r = read("live_rtc.c")
        self.assertIn('use_log_keep("live link: stuck at %s;', body(r, "void live_rtc_close(void)"))
        self.assertIn("s_step_ms[st] = since_open();", body(r, "static int on_state("))
        self.assertIn('use_log_keep("live link: not up %d ms after the press, once more;', self.lv)


class MacEndsTheFirst(unittest.TestCase):
    def test_old_session_closed_as_the_new_call_comes(self):
        import sys
        import threading
        import time
        sys.path.insert(0, str(ROOT / "companion"))
        import puffs_live_link
        made = []

        class S:
            def __init__(self):
                self.stops, self.carried, self.sid = 0, False, f"s{len(made)}"
                made.append(self)
            def start(self, offer): return "v=0"
            def stop(self): self.stops += 1
            def let_go(self): self.carried = True
        link = puffs_live_link.Link(lambda *a: S(), log=lambda *a: None)
        gone = threading.Event()
        t = threading.Thread(target=link.call, args=("v=0", "marin", lambda k, p: not gone.is_set()), daemon=True)
        t.start()
        time.sleep(0.2)
        gone.set()                       # Puffs closed that line: its link never came up
        t.join(5)
        self.assertTrue(made[0].carried)
        two = threading.Event()
        t2 = threading.Thread(target=link.call, args=("v=0", "marin", lambda k, p: not two.is_set()), daemon=True)
        t2.start()
        time.sleep(0.2)
        self.assertEqual((made[0].stops, made[1].stops), (1, 0))
        two.set()
        t2.join(5)


if __name__ == "__main__":
    unittest.main()
