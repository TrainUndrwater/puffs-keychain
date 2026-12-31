"""Next and Previous are never sent a second way after silence (30 Dec): the track is read before and after, and only
an order the speaker plainly never got goes out once more. The real skip() from sonos_direct.c with a made-up speaker and clock."""
import ctypes
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware/main"
SD, M = (FW / "sonos_direct.c").read_text(), (FW / "music.c").read_text()
PRE = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define pdMS_TO_TICKS(x) (x)
#define music_log(...) ((void)0)
static int64_t ms = 1000; static bool s_sent, s_once; static char s_err[8], s_rx[8];
/* mode of the order: 0 answered, 1 done but no answer, 2 lost, no answer, 3 refused, 4 couldn't connect, 5 done late (after 1 s) but no answer */
int mode, silent_from, silent_to, before_silent, radio; int orders, songs = 7, pos = 30, unsafe; static int64_t late;
static int64_t now_ms(void) { return ms; }
static void settle(void) { if (late && ms >= late) { late = 0; songs++; pos = 0; } }
static void vTaskDelay(int d) { ms += d; settle(); }
static bool sp_text(const char *x, const char *tag, char *o, size_t n)
{
    if (!strcmp(tag, "Track")) snprintf(o, n, "%d", radio ? 1 : songs);
    else if (!strcmp(tag, "TrackURI")) snprintf(o, n, "x:%d", radio ? 1 : songs);
    else snprintf(o, n, "0:00:%02d", pos);
    return true;
}
static bool avt(const char *ip, const char *a, const char *x)
{
    s_err[0] = 0; settle();
    if (!strcmp(a, "GetPositionInfo")) {
        if (before_silent && !orders) { ms += 2500; return false; }
        if (orders && silent_to && ms < silent_to) { ms += 2500; settle(); return false; }
        ms += 40; pos += 1; s_sent = true; return true;
    }
    if (!s_once) unsafe++;
    if (mode == 4) { s_sent = false; ms += 900; return false; }
    orders++; s_sent = true;
    int m = orders > 1 && mode == 2 && silent_from ? 0 : mode;
    if (m == 0) { ms += 80; songs++; pos = 0; return true; }
    if (m == 3) { strcpy(s_err, "711"); return false; }
    ms += 2500;
    if (m == 1) { songs++; pos = 0; }
    if (m == 5) late = ms + 1000;
    return false;
}
"""


class SkipOnce(unittest.TestCase):
    def run_(self, **k):
        cut = SD[SD.index("#define SKIP_MS"):SD.index("bool sd_act(")]
        with tempfile.TemporaryDirectory() as d:
            c, so = pathlib.Path(d, "a.c"), pathlib.Path(d, "a.so")
            c.write_text(PRE + cut + '\nint go(void) { return skip("1", "Next"); }\nint said_no(void) { return *s_err != 0; }\nint took(void) { return (int)(ms - 1000); }\n')
            subprocess.run(["cc", "-w", "-shared", "-fPIC", "-o", str(so), str(c)], check=True)
            L = ctypes.CDLL(str(so))
            for a, b in k.items():
                ctypes.c_int.in_dll(L, a).value = b
            ok = L.go()
            v = lambda n: ctypes.c_int.in_dll(L, n).value  # noqa: E731
            self.assertEqual(v("unsafe"), 0)          # its own connection, never resent below
            self.assertLessEqual(v("songs"), 8)       # never two songs on
            self.assertLess(L.took(), 15000)
            return ok, v("orders"), bool(L.sd_skip_sent() & 1), L.said_no()

    def test_answered(self):
        self.assertEqual(self.run_(mode=0), (1, 1, True, 0))

    def test_done_without_an_answer_is_done(self):
        self.assertEqual(self.run_(mode=1), (1, 1, True, 0))
        self.assertEqual(self.run_(mode=5), (1, 1, True, 0))          # a second late
        self.assertEqual(self.run_(mode=1, silent_to=8000), (1, 1, True, 0))

    def test_lost_goes_out_once_more_and_no_third_time(self):
        self.assertEqual(self.run_(mode=2, silent_from=1), (1, 2, True, 0))
        self.assertEqual(self.run_(mode=2), (0, 2, True, 0))

    def test_silent_all_along_is_left_alone(self):
        self.assertEqual(self.run_(mode=1, silent_to=10 ** 8), (0, 1, True, 0))

    def test_silent_before_or_unreachable_nothing_went_out(self):
        self.assertEqual(self.run_(before_silent=1), (0, 0, False, 0))
        self.assertEqual(self.run_(mode=4), (0, 0, False, 0))

    def test_refused_is_an_answer(self):
        self.assertEqual(self.run_(mode=3)[:2] + (self.run_(mode=3)[3],), (0, 1, 1))

    def test_wired_in(self):
        act = SD[SD.index("bool sd_act("):SD.index("bool sd_svol(")]
        self.assertIn('return skip(c->ip, "Next")', act)
        self.assertIn('return skip(c->ip, "Previous")', act)
        self.assertNotIn('avt(c->ip, "Next"', SD)
        self.assertIn("if (s_once || now_ms() - t0 > 400) break;", SD)
        self.assertIn("if (ok || sd_refused() || sd_skip_sent())", M)   # the Mac only when nothing went out

    def test_a_wish_is_sent_as_itself_never_as_a_toggle(self):       # 30 Dec: "toggle" sent twice undoes itself
        for src in (SD, M):
            self.assertNotIn('"toggle"', src)
            self.assertNotIn("toggle=1", src)
        self.assertIn("if (in == !strcmp(z->coord, cur->coord)) return true;", SD)
        self.assertIn("speaker_heard(ip, answered, asked);", SD)


if __name__ == "__main__":
    unittest.main()
