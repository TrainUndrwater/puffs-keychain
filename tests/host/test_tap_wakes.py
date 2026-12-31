"""31 Dec: a tap on the time did nothing on battery: with the chip asleep a short tap was over before the glass was read again.
The touch's line wakes the screen by itself; and the touch that wakes, from any resting state or the fade, presses nothing."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
DRV = r'''
#include "wake_touch_logic.h"
static wt_t w;
void start(void) { w = (wt_t){ 0 }; }
void line(long long now) { wt_line(&w, now); }
bool rd(long long now, bool down, bool resting) { return wt_read(&w, now, down, resting); }
bool woke(bool low, bool seen, bool pin, bool button, bool moved) { return wt_woke(low, seen, pin, button, moved); }
'''


def body(src, sig):
    i = src.index(sig)
    return src[i:src.index("\n}\n", i)]


class TapWakes(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = Path(tempfile.mkdtemp())
        (d / "t.c").write_text(DRV)
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Werror", "-I", str(FW), "-o", str(d / "t.so"), str(d / "t.c")], check=True)
        L = cls.L = ctypes.CDLL(str(d / "t.so"))
        L.line.argtypes = [ctypes.c_longlong]
        L.rd.argtypes = [ctypes.c_longlong, ctypes.c_bool, ctypes.c_bool]
        L.woke.argtypes = [ctypes.c_bool] * 5
        L.rd.restype = L.woke.restype = ctypes.c_bool

    def test_the_waking_touch_presses_nothing_till_it_lifts(self):
        L = self.L
        L.start()
        t = [L.rd(ms, True, ms < 100) for ms in range(0, 1500, 20)]   # it wakes at 100 ms and is held on: none of it counts
        self.assertTrue(all(t))
        self.assertFalse(L.rd(1500, False, False))
        self.assertTrue(L.rd(1520, True, False))                       # a flicker is still the same touch
        for ms in range(1540, 1640, 20):
            L.rd(ms, False, False)
        self.assertFalse(L.rd(1640, True, False))                      # the next one is a touch as any

    def test_a_touch_that_began_awake_is_not_eaten(self):
        L = self.L
        L.start()
        self.assertFalse(L.rd(0, True, False))
        self.assertFalse(L.rd(20, True, True))                         # the rest came under the finger
        L.rd(40, False, True)
        self.assertTrue(L.rd(60, True, True))

    def test_woken_by_the_line(self):
        L = self.L
        L.start()
        L.line(1000)
        L.rd(1010, False, False)                                       # not read yet
        self.assertTrue(L.rd(1100, True, False))                       # the same finger, still down
        L.start()
        L.line(1000)
        for ms in range(1010, 1260, 10):
            L.rd(ms, False, False)                                     # it was a short tap
        self.assertFalse(L.rd(1270, True, False))

    def test_what_brought_the_chip_up(self):
        w = self.L.woke
        self.assertTrue(w(True, False, True, False, False))            # its line still down
        self.assertTrue(w(False, False, True, False, False))           # a pin, and none is active any more: a short pulse
        self.assertTrue(w(False, True, True, False, True))             # the tap shook the case too
        self.assertFalse(w(False, False, True, False, True))           # carried about
        self.assertFalse(w(False, False, True, True, False))           # the button
        self.assertFalse(w(False, False, False, False, False))         # Wi-Fi's beacon, the timer

    def test_every_rest_state_wakes(self):
        m, p, u = (FW / "main.c").read_text(), (FW / "pwrsleep.c").read_text(), (FW / "ui_fps.c").read_text()
        # the chip asleep between beacons (the time, and dark by day) and in naps (dark at night)
        light = m[m.index("if (pwrsleep_light_pin() ||"):][:400]
        self.assertLess(light.index("pwrsleep_light(false);"), light.index("if (pwrsleep_light_touch()) line_woke();"))   # LVGL runs first
        self.assertIn("if (w == NAP_TOUCH) line_woke();", m)
        loop = m[m.index("if (lv_display_get_inactive_time(NULL) < 400) {"):]
        self.assertLess(loop.index("if (pwrsleep_light_touch()) line_woke();"), loop.index("screen_maybe_sleep("))   # as it let go for a minute
        woke = body(m, "static void line_woke(void)")
        for x in ("if (s_screen == SCREEN_AWAKE) return;", "ui_fps_eat();", "screen_wake();", 'owner_mark("touch line");'):
            self.assertIn(x, woke)
        cb = body(p, "static esp_err_t light_woke(")
        self.assertIn("GPIO.status & BIT(PIN_TOUCH)", cb)
        self.assertIn("> WT_DEAF_US", cb)
        self.assertIn("NAP_PIN : NAP_TOUCH;", body(p, "nap_wake_t pwrsleep_nap("))
        # the chip up (the charger, the first seconds, the fade): the glass is read
        e = body(u, "static void eat(lv_indev_data_t *d)")
        self.assertIn("!app_screen_awake() || app_screen_fading()", e)
        self.assertIn("lv_display_trigger_activity(NULL);", e)
        self.assertIn("lv_display_get_inactive_time(NULL)", body(m, "static void fade_cb("))
        self.assertEqual(u.count("    eat(d);\n"), 2)                  # a finger, and a made-up stroke

    def test_each_is_in_the_log(self):
        n = body((FW / "main.c").read_text(), "static void line_note(void)")
        for x in ("a finger read after", "already lifted", "in 5 min", "batlog(l);"):
            self.assertIn(x, n)


if __name__ == "__main__":
    unittest.main()
