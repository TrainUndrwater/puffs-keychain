"""A picture that leaves the screen is done as it's gone (29 Dec: Alerts was off the glass after ~0.2 s, and its spring went on
unseen to 0.53 s with the pal held still)."""
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware/main"
LV = r"""#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef struct { int paused; } lv_timer_t;
uint32_t lv_tick_get(void); lv_timer_t *lv_timer_create(void (*cb)(lv_timer_t *), uint32_t ms, void *u);
void lv_timer_resume(lv_timer_t *); void lv_timer_pause(lv_timer_t *); void lv_timer_ready(lv_timer_t *);
"""
MAIN = r"""
#include <assert.h>
#include <stdio.h>
#include "lvgl.h"
#include "gesture_physics.h"
static uint32_t now; static lv_timer_t tm; static void (*step)(lv_timer_t *);
uint32_t lv_tick_get(void) { return now; }
lv_timer_t *lv_timer_create(void (*cb)(lv_timer_t *), uint32_t ms, void *u) { (void)ms; (void)u; step = cb; return &tm; }
void lv_timer_resume(lv_timer_t *t) { t->paused = 0; } void lv_timer_pause(lv_timer_t *t) { t->paused = 1; } void lv_timer_ready(lv_timer_t *t) { (void)t; }
static int at, dones; static void put(void *o, int32_t v) { (void)o; at = v; } static void end(void *o) { (void)o; dones++; }
static int run(float from, float to, float v, float r, float d, bool leaves)
{
    int obj; dones = 0;
    gp_spring(&obj, put, end, from, to, v, r, d);
    if (leaves) gp_spring_leaves(&obj);
    int t = 0;
    while (!dones && t < 3000) { now += 16; t += 16; step(&tm); }
    assert(dones == 1 && at == (int)to && !gp_spring_running(&obj));   /* exactly there, once */
    return t;
}
int main(void)
{
    struct { float from, to, v, r, d; } S[] = { { 0, -466, -3, .32f, 1 }, { 0, 466, 3, .32f, 1 }, { 0, -466, 0, .40f, .90f }, { 400, 0, -3, .32f, 1 }, { -370, -466, -2.5f, .40f, .90f } };   /* flicks, the idle close, a sheet, a swipe let go */
    for (int i = 0; i < 5; i++) {
        int all = run(S[i].from, S[i].to, S[i].v, S[i].r, S[i].d, false), gone = run(S[i].from, S[i].to, S[i].v, S[i].r, S[i].d, true);
        printf("%d->%d ", all, gone);
        fflush(stdout); assert(S[i].v ? gone < all * 7 / 10 : gone < all);   /* a flick's: a third less at least */
    }
    assert(run(0, -466, -3, .32f, 1, false) > 300);   /* the next one settles as ever: the word is for one spring only */
    gp_spring_leaves(NULL);
    return 0;
}
"""


class Leaves(unittest.TestCase):
    def test_done_as_its_gone(self):
        with tempfile.TemporaryDirectory() as d:
            t = pathlib.Path(d)
            (t / "lvgl.h").write_text(LV)
            (t / "t.c").write_text(MAIN)
            subprocess.run(["cc", "-std=gnu11", "-fsanitize=address,undefined", "-I", t, "-I", FW, t / "t.c", FW / "gesture_physics.c", "-lm", "-o", t / "t"], check=True)
            r = subprocess.run([t / "t"], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_every_close_says_so(self):
        w, n = (FW / "watch.c").read_text(), (FW / "nav.c").read_text()
        self.assertEqual(len(re.findall(r"gp_spring_leaves\(&s_sw_y\);", w)), 3)   # the flick, the drag let go, the idle close
        self.assertIn("if (gone) gp_spring_leaves(&s_sw_y);", w)
        self.assertIn("if (!open) gp_spring_leaves(&s_v[which]);", n)              # Messages and the drawer


if __name__ == "__main__":
    unittest.main()
