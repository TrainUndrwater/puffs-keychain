"""Every sheet comes to rest fully open or fully shut (sheet_rest.h), and nothing opens by itself while one moves or a finger is
down. 31 Dec: Music opened by itself under Now as a finger pulled Now down; the lift went to Music and Now stood half way, with
the drawer behind it later."""
import pathlib
import random
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def read(n):
    return (FW / n).read_text()


def body(src, sig):
    b = src[src.index(sig):]
    return b[:b.index("\n}\n")]


# A phone of four sheets: a finger pulls one, may leave without its let-go being heard, may take another one mid way.
SIM = r"""
#include <stdio.h>
#include <stdlib.h>
#include "sheet_rest.h"
#define N 4
static float v[N], to[N]; static bool spring[N];
#define S(i) static float at##i(void) { return v[i]; } static bool loose##i(void) { return v[i] > 0 && v[i] < 1 && !spring[i]; } \
             static void fin##i(bool o) { to[i] = o; spring[i] = true; }
S(0) S(1) S(2) S(3)
static const sheet_t T[N] = { { "a", at0, loose0, fin0 }, { "b", at1, loose1, fin1 }, { "c", at2, loose2, fin2 }, { "d", at3, loose3, fin3 } };
int main(int argc, char **argv)
{
    int64_t since = 0; int early = 0;
    char what; int ms, i; float x;
    long now = 1000; bool finger = false; int64_t up = 0;
    while (scanf(" %c %d %d %f", &what, &ms, &i, &x) == 4) {
        if (what == 'p') { finger = true; v[i] = x; spring[i] = false; }                 // pulled to x
        if (what == 'l') { finger = false; up = now; to[i] = x; spring[i] = true; }      // let go, heard
        if (what == 'x') { finger = false; up = now; }                                   // let go, not heard
        if (what == 's') spring[i] = false;                                              // its spring was taken
        for (long end = now + ms; now < end; now += 10) {
            for (int k = 0; k < N; k++) if (spring[k]) { v[k] += to[k] > v[k] ? .05f : -.05f; if (v[k] <= .001f || v[k] >= .999f) { v[k] = to[k]; spring[k] = false; } }
            bool held = finger;
            const sheet_t *g = sheets_rest(T, N, finger, now, &since);
            if (g && held) early++;
            (void)up;
        }
    }
    printf("%d %.3f %.3f %.3f %.3f\n", early, v[0], v[1], v[2], v[3]);
}
"""


class Rest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "s.c").write_text(SIM)
        cls.exe = d / "s"
        subprocess.run(["cc", "-w", f"-I{FW}", "-o", str(cls.exe), str(d / "s.c"), "-lm"], check=True)

    def end(self, script):
        out = subprocess.run([str(self.exe)], input=script, capture_output=True, text=True, check=True).stdout.split()
        return int(out[0]), [float(x) for x in out[1:]]

    def test_every_pair_at_any_moment_with_the_lift_lost(self):
        for a in range(4):
            for b in range(4):
                for ms in range(10, 400, 30):
                    for pos in (0.1, 0.45, 0.55, 0.9):
                        early, v = self.end(f"p {ms} {a} {pos}\nx {ms} {a} 0\np 50 {b} 0.6\nx 1500 {b} 0\n")
                        self.assertEqual(early, 0)
                        self.assertTrue(all(x in (0.0, 1.0) for x in v), (a, b, ms, pos, v))

    def test_never_under_a_finger_and_to_the_nearer_end(self):
        self.assertEqual(self.end("p 5000 1 0.5\n")[1][1], 0.5)
        self.assertEqual(self.end("p 50 2 0.6\nx 900 2 0\n")[1][2], 1.0)
        self.assertEqual(self.end("p 50 2 0.4\nx 900 2 0\n")[1][2], 0.0)
        self.assertEqual(self.end("p 50 2 0.4\nl 900 2 1\n")[1][2], 1.0)   # a let-go that was heard decides

    def test_random(self):
        r = random.Random(1231)
        for _ in range(300):
            s = ""
            for _ in range(r.randint(2, 12)):
                i, k = r.randrange(4), r.random()
                s += f"p {r.randrange(10, 300)} {i} {r.random():.3f}\n"
                s += (f"l {r.randrange(10, 300)} {i} {r.randrange(2)}\n" if k < .5 else f"x {r.randrange(10, 300)} {i} 0\n") + (f"s 10 {i} 0\n" if k > .8 or k < .1 else "")
            early, v = self.end(s + "x 2500 0 0\n")
            self.assertEqual(early, 0)
            self.assertTrue(all(x in (0.0, 1.0) for x in v), (s, v))


class Wired(unittest.TestCase):
    def test_one_rule_for_all(self):
        n = read("nav.c")
        t = n[n.index("static const sheet_t SHEETS[] = {"):]
        t = t[:t.index("};")]
        for w in ("tray_loose", "chat_loose", "watch_sheet_loose", "app_loose"):
            self.assertIn(w, t)
        self.assertIn("sheets_tick();", body(n, "void nav_tick(void)"))
        self.assertEqual(sum(f.read_text().count("sheets_rest(SHEETS") for f in FW.glob("*.c")), 1)
        self.assertNotIn("settling it", n)                                       # the old one, for two of them
        k = body(n, "static void sheets_tick(void)")
        self.assertIn("s_drag = DRAG_NONE;", k)

    def test_now_and_alerts(self):
        w = read("watch.c")
        self.assertIn("(s_pulling || s_sheet_drag || s_sw_y) && !gp_spring_running(&s_sw_y)", w)
        b = body(w, "void watch_pull_begin(void)")
        self.assertIn('watch_close_now("pulled again");', b)                     # ended properly, not cleaned up on the way in
        self.assertNotIn("close_all();", b)
        i = body(w, "void watch_idle_close(const char *why)\n")                   # the talk button: a pull under the finger goes too
        self.assertIn("if (s_pulling) watch_pull_end(false, 0);", i)
        self.assertIn("if (s_pulling) { s_pulling = false;", body(w, "void watch_close_now(const char *why)"))

    def test_opening_one_closes_the_other(self):
        n = read("nav.c")
        for f in ("static void go(lv_obj_t *target", "static void settle_v(int which", "static void reply_arrived(void)\n{", "void nav_chat_open_now(void)"):
            self.assertIn("watch_give_way(", body(n, f), f)

    def test_nothing_opens_itself_while_something_moves(self):
        s = body(read("nav.c"), "bool nav_still(void)")
        for w in ("!ui_finger_down()", "!nav_sheets_moving()", "!gp_spring_any()"):
            self.assertIn(w, s)
        self.assertIn("cam_alert_showing() || !nav_still())) {", read("music.c"))
        self.assertIn("home = home && !watch_active();", read("music.c"))
        self.assertIn("nav_still()", read("cam_alert.c"))
        self.assertEqual(len(re.findall(r"talk == TALK_IDLE && !avatar_reply_busy\(\)[^{]*nav_still\(\)\) \{", read("main.c"))), 2)   # a watch's question, a draft


if __name__ == "__main__":
    unittest.main()
