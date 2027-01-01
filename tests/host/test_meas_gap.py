"""29 Dec: each fps line also says the longest wait between two pictures, which an average hides. Not the wait before the
first one, and not a finger holding still (nothing to draw then)."""
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
M = (FW / "ui_meas.c").read_text()


def fn(head):
    i = M.index(head + "\n{")
    return M[i:M.index("\n}\n", i) + 3]


PROG = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
typedef int lv_event_t;
enum { LV_EVENT_RENDER_START, LV_EVENT_RENDER_READY };
static int64_t now_us;
#define esp_timer_get_time() now_us
#define lv_event_get_code(e) (*(e))
#define STILL_US 60000
#define STILL_PX 2
#define STOP_MS 120
static int named, named_ms; static void who_ran(int ms, const char *what) { if (ms >= STOP_MS) { named = what[0]; named_ms = ms; } }
static const char *s_name = "x";
static bool s_asked;
static int64_t s_r0, s_render_us, s_seen;
static int s_first = -1, s_frames, s_max, s_gap;
static int64_t s_still_us, s_run_us;
#define STILL_RUN_US 150000
#define ASLEEP_US 2000000
%s
static void pic(int at) { int e = LV_EVENT_RENDER_START; now_us = at * 1000 - 9000; render_cb(&e); e = LV_EVENT_RENDER_READY; now_us = at * 1000; render_cb(&e); }
static void touch(int at, int x) { now_us = at * 1000; ui_meas_finger(true, x, 0); }
int main(void) {
    pic(500); assert(s_gap == 0);                       /* the wait before the first: left out */
    now_us = 505000; ui_meas_finger(false, 1, 0); touch(510, 1); pic(520); touch(530, 2); touch(538, 2); pic(545); assert(s_gap == 25);
    touch(550, 3); pic(700); assert(s_gap == 155);      /* stuck: no reads came */
    for (int t = 705; t < 3000; t += 10) touch(t, 4);   /* holding still for two seconds */
    touch(3000, 5); pic(3030); assert(s_gap == 155);
    for (int t = 3040; t < 3500; t += 10) touch(t, 5 + (t / 10) % 3);   /* resting, its point trembling */
    pic(3510); assert(s_gap == 155 && named == 'w' && named_ms == 155);
    for (int t = 3520; t < 3700; t += 10) touch(t, 5 + (t - 3500) / 10);   /* a slow drag with nothing drawn: counted */
    pic(3710); assert(s_gap > 155); s_gap = 155;
    pic(3910); assert(s_gap == 200);                    /* no finger (a glide): counted */
    for (int t = 3920; t < 4300; t += 10) { now_us = t * 1000; ui_meas_finger(false, 0, 0); }   /* 31 Dec: no finger and nothing to draw */
    pic(4310); assert(s_gap == 200);
    s_asked = true; for (int t = 4320; t < 4600; t += 10) { now_us = t * 1000; ui_meas_finger(false, 0, 0); }   /* asked for and not drawn */
    pic(4610); assert(s_gap == 300);
    /* still time: only with nothing asked for */
    s_still_us = s_run_us = 0;
    for (int t = 4620; t <= 5010; t += 10) { now_us = t * 1000; ui_meas_finger(false, 0, 0); }
    still_ends(); assert(s_still_us == 400000); s_asked = true; pic(5020);
    for (int k = 0; k < 20; k++) { int t = 5020 + k * 30; now_us = (t + 10) * 1000; ui_meas_finger(false, 0, 0); still_ends(); s_asked = true; pic(t + 30); }
    assert(s_still_us == 400000);                       /* the pause between two pictures of a movement is part of its speed */
    now_us = 6020 * 1000; ui_meas_finger(false, 0, 0); still_ends(); assert(s_still_us == 400000);   /* LVGL had no turn for 400 ms: a stop */
    s_asked = true; pic(6030); now_us = 396030 * 1000LL; still_ends(); assert(s_still_us == 390400000);   /* asleep */
    s_asked = true; now_us += 9000000; still_ends(); assert(s_still_us == 390400000);   /* asked for and never drawn: a freeze */
    return 0;
}
"""


class Gap(unittest.TestCase):
    def test_what_counts(self):
        with tempfile.TemporaryDirectory() as d:
            c = pathlib.Path(d) / "t.c"
            c.write_text(PROG.replace("%s", fn("static void render_cb(lv_event_t *e)") + fn("static void still_ends(void)   // something is asked for, or the measurement is over") + fn("static void still_read(int64_t now)   // a read with nothing to draw; one that came late isn't counted: something had LVGL's core") + fn("void ui_meas_finger(bool down, int x, int y)   // ui_fps.c, each read of the touch (the LVGL task): none come while it's stuck")))
            subprocess.run(["cc", "-std=gnu11", "-Wall", str(c), "-o", f"{d}/t"], check=True)
            subprocess.run([f"{d}/t"], check=True)

    def test_wired(self):
        self.assertIn('flush wait %d), gap %d ms%s%s", name,', M)
        self.assertIn('if (s_frames < 3) {', M)
        self.assertIn('s_frames * 1000.0f / moved', M)
        self.assertIn("s_frames = s_max = s_gap = 0;", M)
        self.assertIn("if (!s_looks || ++n < 10) return;", M)   # looks only while something is measured
        self.assertIn("ui_meas_finger(down, d->point.x, d->point.y);", (FW / "ui_fps.c").read_text())


class Dots(unittest.TestCase):
    def test_every_dot_of_a_haptic_shows(self):             # Music down and Silent on: the first dot was cut (29 Dec)
        t = (FW / "haptic_lab.c").read_text()
        g = t[t.index("static void x_glyph("):t.index("static const char *x_use(")]
        self.assertNotIn("LV_SIZE_CONTENT", g)
        self.assertIn("lv_obj_set_size(g, x > 5 ? x - 5 : 1, 30);", g)


if __name__ == "__main__":
    unittest.main()
