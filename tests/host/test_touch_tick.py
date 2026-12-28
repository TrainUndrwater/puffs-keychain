"""Finger-watching 10 ms timers pause once the finger is up (24 Dec backlog: three or more ran all day, each a wake
of the LVGL task with nothing to do). The pointer's read wakes them on a press, whatever it lands on; the made-up
strokes of the test hooks and the screen pass wake them too, since they sit in front of that read."""
import unittest
from pathlib import Path

MAIN = Path(__file__).resolve().parents[2] / "firmware" / "main"


def read(name):
    return (MAIN / name).read_text()


def fn(src, head):
    f = src[src.index(head):]
    return f[:f.index("\n}\n")]


class TouchTick(unittest.TestCase):
    def test_in_the_build(self):
        self.assertIn('"ui_touch_tick.c"', read("CMakeLists.txt"))

    def test_every_finger_timer_uses_it(self):
        self.assertIn("ui_touch_tick_create(pull_down_tick, NULL);", read("nav.c"))
        self.assertIn("ui_touch_tick_create(tick, pg);", read("ui_pager.c"))
        self.assertIn("ui_touch_tick_create(tick, NULL);", read("ui_sheet_pull.c"))
        for f, tick in (("nav.c", "static void pull_down_tick(lv_timer_t *t)"), ("ui_pager.c", "static void tick(lv_timer_t *t)"),
                        ("ui_sheet_pull.c", "static void tick(lv_timer_t *t)")):
            body = fn(read(f), tick)
            up = body[body.index("!= LV_INDEV_STATE_PRESSED") if "!= LV_INDEV_STATE_PRESSED" in body else body.index("if (!pressed)"):]
            self.assertIn("ui_touch_tick_idle(t);", up[:up.index("return;")], f)   # paused only after the lift is handled
        for f in ("nav.c", "ui_pager.c", "ui_sheet_pull.c"):
            self.assertNotRegex(read(f), r"lv_timer_create\((pull_down_tick|tick), 10")

    def test_a_press_wakes_them_whatever_it_lands_on(self):
        t = read("ui_touch_tick.c")
        r = fn(t, "static void read_cb(lv_indev_t *in, lv_indev_data_t *d)")
        self.assertIn("if (s_real_read) s_real_read(in, d);", r)
        self.assertIn("if (d->state == LV_INDEV_STATE_PRESSED) ui_touch_tick_wake();", r)
        self.assertIn("lv_indev_set_read_cb(in, read_cb);", t)
        w = fn(t, "void ui_touch_tick_wake(void)")
        self.assertIn("lv_timer_resume(s_t[i]); lv_timer_ready(s_t[i]);", w)
        i = fn(t, "void ui_touch_tick_idle(lv_timer_t *t)")
        self.assertIn("if (!s_hooked) return;", i)                                   # never asleep without the wake
        self.assertIn("lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED) return;", i)   # a press between ticks

    def test_made_up_strokes_wake_them(self):
        self.assertIn("ui_touch_tick_wake();", fn(read("test.c"), "static void read_cb(lv_indev_t *in, lv_indev_data_t *d)"))
        self.assertIn("if (d->state == LV_INDEV_STATE_PRESSED) ui_touch_tick_wake();",
                      fn(read("ui_fps.c"), "static void read_cb(lv_indev_t *in, lv_indev_data_t *d)"))


if __name__ == "__main__":
    unittest.main()
