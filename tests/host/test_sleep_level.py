"""31 Dec: the sleeping clock's two levels, day and night, and the one in use are three separate values. main.c's rest functions
and rest_level.c are run against a pretend panel, clock and flash (test_rest_screen.py)."""
import re
import unittest
from test_rest_screen import RUN, FW, body, cc


def read(f):
    return (FW / f).read_text()


class SleepLevel(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.run_ = staticmethod(cc(RUN))

    def go(self, *a):
        return self.run_(*a).strip()

    def end(self, *a):
        return re.split(r"[\])]", self.go(*a))[-1].strip()

    def test_starts_at_15_by_day_and_5_by_night(self):
        self.assertEqual(self.end("usb", 62), "time 15")
        self.assertEqual(self.end("usb", "dark", 62), "time 5")

    def test_the_slider_never_moves_it(self):
        for s in (10, 40, 100):
            self.assertEqual(self.end("usb", f"slider {s}", 62), "time 15")
            self.assertEqual(self.end("usb", "dark", f"slider {s}", 62), "time 5")

    def test_it_never_moves_the_slider(self):
        out = self.go("usb", 62, "sleepbright day 33", "sleepbright night 4", 2, "flash", "wake")
        self.assertIn("(day 33 night 4 slider 0, ", out)       # its own keys only
        self.assertTrue(out.endswith("(max 70, stage 0) awake 70"), out)

    def test_at_once_while_the_clock_shows_and_no_wake(self):
        out = self.go("usb", 62, "flash", "sleepbright day 30", "ms 10", "ms 150", "ms 200", 1, "flash")
        steps = [int(x) for x in re.findall(r"\((\d+)\)", out)]
        self.assertEqual(steps[0], 38)                         # 15 % of 255
        self.assertTrue(38 < steps[1] < 76, steps)             # on its way
        self.assertEqual(steps[2], 76)
        self.assertTrue(out.endswith("time 30"), out)
        self.assertEqual(len(set(re.findall(r"woke (\d+)", out))), 1)
        self.assertEqual(out.count("sleeping brightness by day: 30%, was 15%"), 1)
        self.assertEqual(self.end("batt", 62, 500, "sleepbright day 30", 110), "off/panel off 0")   # no touch: its wait goes on

    def test_only_the_one_that_was_named(self):
        self.assertEqual(self.end("usb", 62, "sleepbright night 9", 1), "time 15")
        self.assertEqual(self.end("usb", "dark", 62, "sleepbright day 30", 1), "time 5")
        self.assertEqual(self.end("usb", "dark", 62, "sleepbright night 9", 1), "time 9")

    def test_over_at_sunset_and_a_touch_on_the_way(self):
        a = ("usb", "15:55", "sleepbright day 30", "sleepbright night 7")
        self.assertEqual(self.end(*a, 62), "time 30")
        self.assertEqual(self.end(*a, 420), "time 7")          # sunset: 15:58
        self.assertEqual(self.end("usb", 62, "sleepbright day 40", "ms 10", "ms 50", "touch"), "awake 70")

    def test_limits(self):
        for bad in ("day 2", "day 41", "day 0", "day 100", "day 015", "night -5", "night 5x", "night", "day ", "day  9", "noon 9", "day 9 ", "9", ""):
            out = self.go("usb", 62, "sleepbright " + bad, 2, "flash")
            self.assertIn("(no)", out, bad)
            self.assertIn("(day 0 night 0 slider 0, 0 writes", out, bad)
            self.assertTrue(out.endswith("time 15"), out)
        for v in (3, 40):
            self.assertEqual(self.end("usb", 62, f"sleepbright day {v}", 2), f"time {v}")

    def test_kept_after_a_restart(self):
        self.assertEqual(self.end("usb", "sleepbright day 22", "sleepbright night 6", 2, "restart", 62), "time 22")
        self.assertEqual(self.end("usb", "dark", "sleepbright day 22", "sleepbright night 6", 2, "restart", 62), "time 6")
        out = self.go("usb", 62, "sleepbright day 15", 2, "flash")   # as it was: nothing said, nothing written
        self.assertIn(" 0 writes", out)
        self.assertNotIn("was", out)

    def test_written_dark_and_napping_too_and_once_nothing_moves(self):
        out = self.go("batt", 700, "light", "sleepbright day 22", 2, "flash")
        self.assertIn("(day 22 night 5 slider 0, 1 writes, light off 1,", out)
        self.assertTrue(out.endswith("off/panel off 0"), out)
        self.assertIn("!rest_level_saving() &&", read("main.c")[read("main.c").index("bool light = s_dot_light"):][:200])
        self.assertIn(" 0 writes", self.go("batt", "move", "sleepbright day 22", 3, "flash"))
        self.assertIn(" 1 writes", self.go("batt", "move", "sleepbright day 22", 3, "still", 1, "flash"))


class Wired(unittest.TestCase):
    def test_apart_from_what_is_learned(self):
        self.assertNotRegex(read("rest_level.c"), r"bright_learn|nav_|\"bright")
        self.assertNotIn("rest_level", read("bright_learn.c") + read("bright_learn.h"))
        self.assertEqual(read("nav.c").count("rest_level_"), 1)   # the command alone, not the slider

    def test_the_command_is_no_test_step(self):
        h = body(read("sync.c"), "static esp_err_t h_show(")
        i = h.index("REST_LEVEL_CMD")
        self.assertLess(i, h.index("owner_guard_refuse("))
        self.assertLess(i, h.index("use_log_test()"))
        self.assertIn("return nav_show(what)", h[i:h.index("owner_guard_refuse(")])   # the one exit that watches the display lock

    def test_flash_from_an_internal_stack(self):   # the web server's is in PSRAM
        c = body(read("rest_level.c"), "bool rest_level_cmd(")
        self.assertNotRegex(c, r"nvs_|save\(|_lock\(")
        self.assertIn("lv_async_call(save, NULL)", read("rest_level.c"))
        m = read("main.c")
        self.assertLess(m.index("nvs_flash_init();"), m.index("    rest_level_load();"))
        self.assertIn('"rest_level.c"', read("CMakeLists.txt"))


if __name__ == "__main__":
    unittest.main()
