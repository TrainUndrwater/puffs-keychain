"""The brightness learned from the hand that sets it: bright_learn.h compiled and run through made-up days, and its places in
the firmware (worked out at a wake, saved at rest, no timer)."""
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731

# Steps: "d1 8:00 set 80", "d1 9:15 use" (woken, touched, rested), "d1 9:15 look" (woken, not touched). Prints the level at each.
SRC = r'''
#include <stdio.h>
#include <stdlib.h>
#include "bright_learn.h"
int main(int c, char **v)
{
    bright_learn_t s = { 0 };
    int pct = 100;
    for (int i = 1; i < c; i++) {
        int d, h, m, p = 0; char w[8];
        sscanf(v[i], "d%d %d:%d %7s %d", &d, &h, &m, w, &p);
        const int64_t t = 1798675200LL + d * 86400LL + h * 3600 + m * 60;
        const int n = bl_wake(&s, t, h * 60 + m);
        if (n) pct = n;
        const int was = pct;
        if (w[0] == 's') bl_touch(&s, t, h * 60 + m, pct = p);
        if (w[0] != 'l' && s.level == pct) bl_good(&s, t, (h * 60 + m) / BL_STEP_MIN, true);
        printf("%d%s ", was, s.ver && !bl_ok(&s) ? "!" : "");
    }
}
'''


class Days(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(SRC)
        subprocess.run(["cc", "-Wall", "-Werror", "-fsanitize=undefined,address", "-I", str(FW), "-o", str(d / "t"), str(d / "t.c")], check=True)
        cls.go = staticmethod(lambda *a: [int(x) for x in subprocess.run([str(d / "t"), *a], capture_output=True, text=True, check=True).stdout.split()])

    def test_nothing_known_nothing_changes(self):
        self.assertEqual(self.go("d1 8:00 use", "d1 23:00 use", "d2 8:00 look"), [100, 100, 100])

    def test_it_stays_where_it_was_put_till_something_else_is_known(self):
        self.assertEqual(self.go("d1 22:20 set 30", "d1 23:00 use", "d2 7:50 look", "d2 15:00 look"), [100, 30, 30, 30])

    def test_morning_and_evening_from_one_day(self):
        got = self.go("d1 22:20 set 30", "d2 8:00 set 80", "d2 13:00 use", "d2 21:00 use", "d2 22:30 use", "d3 7:50 look", "d3 8:10 use", "d3 18:00 use", "d3 22:30 use")
        self.assertEqual(got, [100, 30, 80, 80, 30, 30, 80, 80, 30])

    def test_the_hand_wins_for_an_hour_then_the_day_goes_on(self):
        day = ["d1 22:20 set 30", "d2 8:00 set 80", "d2 21:00 use"]
        got = self.go(*day, "d2 22:00 set 95", "d2 22:40 look", "d2 23:10 look")
        self.assertEqual(got[-2:], [95, 30])

    def test_one_odd_afternoon_isnt_a_habit_and_two_are(self):
        base = ["d0 8:00 set 80", "d0 14:50 use", "d0 17:10 use", "d1 15:00 set 10", "d1 17:10 set 80"]
        self.assertGreaterEqual(self.go(*base, "d2 15:05 look")[-1], 35)
        self.assertEqual(self.go(*base, "d2 14:55 look", "d2 17:20 look")[-2:], [80, 80])     # around it as before
        self.assertLessEqual(self.go(*base, "d2 15:00 set 10", "d2 17:10 set 80", "d3 15:05 look")[-1], 25)

    def test_an_odd_afternoon_put_right_is_forgotten(self):
        got = self.go("d0 8:00 set 80", "d0 14:50 use", "d1 15:00 set 10", "d1 15:50 use", "d1 17:10 set 80", "d2 15:05 set 80", "d2 16:20 use", "d3 15:05 set 80", "d3 16:20 use", "d4 15:05 look", "d4 15:55 look")
        self.assertGreaterEqual(min(got[-2:]), 70)

    def test_looking_for_the_level_is_one_change(self):
        a = self.go("d1 21:00 set 80", "d1 22:18 set 60", "d1 22:19 set 45", "d1 22:21 set 30", "d2 9:00 set 80", "d2 22:25 look")
        b = self.go("d1 21:00 set 80", "d1 22:18 set 30", "d1 22:21 use", "d2 9:00 set 80", "d2 22:25 look")
        self.assertEqual(a[-1], b[-1])

    def test_no_look_teaches_nothing(self):   # a camera alert at 5 PM isn't someone happy with last night's level
        got = self.go("d1 22:20 set 30", "d2 17:00 look", "d2 17:30 set 80", "d2 22:30 look", "d3 17:35 look")
        self.assertEqual(got[-2:], [30, 80])

    def test_three_weeks_of_someone(self):
        """Wakes all day, a wanted level that drifts, moved only when it's over 12 points off: ever fewer changes."""
        import random
        r = random.Random(4)
        want = lambda m: 35 if m < 390 else 60 if m < 480 else 90 if m < 1020 else 65 if m < 1260 else 45 if m < 1330 else 25  # noqa: E731
        days, steps = [], []
        level = 100
        for d in range(21):
            n, late = 0, r.randint(-15, 15)
            for m in sorted(r.sample(range(400, 1430), 40)):
                w = want(m + late) + r.randint(-4, 4)
                level = self.go(*steps, f"d{d} {m // 60}:{m % 60:02} look")[-1]
                move = abs(level - w) > 12
                n += move
                steps.append(f"d{d} {m // 60}:{m % 60:02} " + (f"set {w}" if move else "use"))
            days.append(n)
        print("changes by hand a day:", days) if __name__ == "__main__" else None
        self.assertGreaterEqual(days[0], 4)
        self.assertLessEqual(sum(days[-7:]) / 7, 1.5, days)


class Wired(unittest.TestCase):
    def test_only_at_a_wake_and_at_rest(self):
        m, c, n = read("main.c"), read("bright_learn.c"), read("nav.c")
        w = m[m.index("static void screen_wake(void)"):]
        w = w[:w.index("\n}\n")]
        self.assertLess(w.index("nav_bright_wake();"), w.index("ramp_start("))             # the ramp goes to the new level
        self.assertEqual(m.count("nav_bright_wake();"), 1)
        d = m[m.index("static void screen_doze(void)   // home's clock alone"):]
        d = d[:d.index("\n}\n")]
        self.assertLess(d.index("nav_bright_rest("), d.index("s_screen = SCREEN_DOZING;"))
        fade = m[m.index("static void fade_drop(void)"):m.index("static void screen_off(const char *why)   // black now")]
        self.assertNotIn("nav_bright_rest", fade)                                          # no flash write while it fades, and
        self.assertNotIn("bright_learn", fade)                                             # its ramp is nobody's choice
        self.assertIn('"bright_learn.c"', read("CMakeLists.txt"))
        self.assertNotIn("timer_create", c)
        wake = c[c.index("int bright_learn_wake("):c.index("void bright_learn_rest(")]
        self.assertNotIn("save", wake)                                                     # no flash write while it lights up
        a = n[n.index("static void bright_apply(int pct, bool done)"):]
        self.assertIn("bright_learn_touch(pct);", a[:a.index("\n}\n")])

    def test_the_sleep_clock_keeps_its_own_levels(self):
        m = read("main.c")
        r = m[m.index("static int rest_pct(void)"):]
        self.assertNotIn("bright", r[:r.index("\n}\n")])


if __name__ == "__main__":
    unittest.main()
