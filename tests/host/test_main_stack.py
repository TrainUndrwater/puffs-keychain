"""Nothing that draws a whole screen runs on the main loop's 7 KB stack: with a place card in Messages its picture for the
idle close left 224 bytes (31 Dec). The hand-over itself is run here with two real threads."""
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware/main"
NAV, WATCH, MAIN = ((FW / f).read_text() for f in ("nav.c", "watch.c", "main.c"))


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


HOST = r"""
#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
typedef int StaticSemaphore_t; typedef int *SemaphoreHandle_t;
#define LV_RESULT_OK 1
#define pdMS_TO_TICKS(x) (x)
static __thread const char *NAME = "main";
static pthread_mutex_t DL = PTHREAD_MUTEX_INITIALIZER;
static volatile int GIVEN, HELD, ALIVE = 1, SCREEN = 1; static void (*volatile PEND)(void *);
static const char *pcTaskGetName(void *t) { (void)t; return NAME; }
static void bsp_display_lock(int t) { (void)t; pthread_mutex_lock(&DL); }
static void bsp_display_unlock(void) { pthread_mutex_unlock(&DL); }
static SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *m) { return m; }
static int xSemaphoreTake(SemaphoreHandle_t s, int ms) { (void)s; for (int i = 0; i <= ms; i++) { if (GIVEN) { GIVEN = 0; return 1; } if (ms) usleep(1000); } return 0; }
static void xSemaphoreGive(SemaphoreHandle_t s) { (void)s; GIVEN = 1; }
static int lv_async_call(void (*f)(void *), void *u) { (void)u; if (!HELD) PEND = f; return !HELD; }
static int lv_async_call_cancel(void (*f)(void *), void *u) { (void)f; (void)u; if (!PEND) return 0; PEND = NULL; return 1; }
CODE
static char WHO[32]; static int RUNS;
static void work(void *a) { snprintf(WHO, sizeof WHO, "%s%s", NAME, (char *)a); RUNS++; }
static void *screen(void *u) { (void)u; NAME = "lvgl"; while (ALIVE) { if (SCREEN) { bsp_display_lock(-1); void (*f)(void *) = PEND; PEND = NULL; if (f) f(NULL); bsp_display_unlock(); } usleep(2000); } return NULL; }
int main(void)
{
    pthread_t t; pthread_create(&t, NULL, screen, NULL);
    nav_on_screen_task(work, "1"); assert(!strcmp(WHO, "lvgl1") && RUNS == 1);     // done on return, over there
    SCREEN = 0; nav_on_screen_task(work, "2"); assert(!strcmp(WHO, "main2") && RUNS == 2 && !PEND);   // not taken: here, and once
    SCREEN = 1; usleep(20000); assert(RUNS == 2);
    HELD = 1; nav_on_screen_task(work, "3"); assert(!strcmp(WHO, "main3") && RUNS == 3); HELD = 0;    // no room to ask: here
    NAME = "lvgl"; nav_on_screen_task(work, "4"); assert(!strcmp(WHO, "lvgl4") && RUNS == 4);         // already there: at once
    NAME = "main"; nav_on_screen_task(work, "5"); assert(!strcmp(WHO, "lvgl5") && RUNS == 5);
    ALIVE = 0; pthread_join(t, NULL); return 0;
}
"""


class MainStack(unittest.TestCase):
    def test_the_hand_over(self):
        i = NAV.index("static struct { void (*fn)(void *); void *arg; SemaphoreHandle_t done; } s_on_screen;")
        code = NAV[i:NAV.index("\n}\n", NAV.index("void nav_on_screen_task(", i)) + 3]
        with tempfile.TemporaryDirectory() as d:
            c = pathlib.Path(d, "t.c")
            c.write_text(HOST.replace("CODE", code))
            subprocess.run(["cc", "-Wall", "-Wno-incompatible-pointer-types-discards-qualifiers", "-o", d + "/t", str(c), "-lpthread"], check=True, capture_output=True)
            subprocess.run([d + "/t"], check=True, timeout=30)

    def test_what_closes_by_itself_goes_through_it(self):
        t = body(NAV, "void nav_tick(void)")
        self.assertIn("chat_idle_tick(false), screens_due = screens_idle_tick(false);", t)      # only looked at here
        self.assertLess(t.rindex("bsp_display_unlock();"), t.index("nav_on_screen_task(idle_close, NULL)"))   # it waits: no lock held
        for f in ("chat_idle_tick(true);", "screens_idle_tick(true);"):
            self.assertIn(f, body(NAV, "static void idle_close(void *u)"))
        self.assertIn("nav_on_screen_task(idle_close_run, (void *)why)", WATCH)                                # Now and Watching; the talk button's too
        self.assertIn("nav_on_screen_task(open_music_cb, NULL)", NAV)

    def test_a_low_stack_is_said(self):
        self.assertRegex(MAIN, r'left < 600 \? ": TOO LITTLE" : ""')


if __name__ == "__main__":
    unittest.main()
