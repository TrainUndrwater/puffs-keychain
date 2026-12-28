"""27 Dec 16:56: Gallery closed with PSRAM's largest piece 32 KB, then 20 s frozen in 'screen' and a freeze restart.
LVGL 9.4 dispatches a draw task whose layer buffer it can't get again at once, forever (lv_refr.c draw_buf_flush:
"while(layer->draw_task_head)"), holding the display lock. flushwatch.c's wrap of lv_draw_layer_alloc_buf now frees
what it can, waits a tick at a time for at most LAYER_FAIL_GIVEUP_MS, then drops the layer's tasks. The model: that
loop, an allocator that always says NULL, time going on one tick per wait."""
import pathlib, subprocess, tempfile, unittest

M = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def rd(n):
    return (M / n).read_text()


MODEL = r'''
#include <assert.h>
#include <stdio.h>
#include <stdbool.h>
#include "layer_fail_logic.h"
static int64_t now_ms;
static bool room;           /* the allocator: NULL unless room */
static int freed_retry;     /* FREE_RETRY asks */
static layer_fail_t lf = LAYER_FAIL_INIT;
/* the wrap, as flushwatch.c: true = a buffer; false = no buffer (dropped: tasks gone) */
static int alloc_buf(int *tasks)
{
    if (room) { layer_fail_ok(&lf); return 1; }
    int act = layer_fail_step(&lf, now_ms);
    if (act == LAYER_FAIL_FREE_RETRY) { freed_retry++; if (room) { layer_fail_ok(&lf); return 1; } }
    else if (act == LAYER_FAIL_WAIT) now_ms += 1;   /* vTaskDelay(1) */
    else *tasks = 0;                                 /* drop_layer_tasks */
    return 0;
}
/* LVGL's loop: while the layer has tasks, dispatch (one task drawn per buffer had) */
static int flush(int tasks)
{
    int64_t t0 = now_ms;
    int spins = 0;
    while (tasks) {
        if (alloc_buf(&tasks)) tasks--;
        assert(++spins < 100000);   /* never endless */
    }
    return (int)(now_ms - t0);
}
int main(void)
{
    room = false;
    int ms = flush(5);
    assert(ms >= LAYER_FAIL_GIVEUP_MS && ms <= LAYER_FAIL_GIVEUP_MS + 2);   /* bounded: one wait */
    assert(freed_retry == 1 && lf.drops == 1);
    ms = flush(3);                       /* the next frame, still no room: dropped at once */
    assert(ms == 0 && lf.drops == 2 && freed_retry == 1);
    now_ms += LAYER_FAIL_LEAN_MS + 1;    /* a while later: it tries (frees, waits) again */
    ms = flush(2);
    assert(ms >= LAYER_FAIL_GIVEUP_MS && freed_retry == 2);
    room = true;                          /* room again: drawn, and the run is over */
    now_ms += LAYER_FAIL_LEAN_MS + 1;
    assert(flush(4) == 0);
    room = false;
    now_ms += LAYER_FAIL_LEAN_MS + 1;
    assert(flush(1) >= LAYER_FAIL_GIVEUP_MS && freed_retry == 3);
    /* a miss that finds room after the free: drawn, no wait */
    now_ms += LAYER_FAIL_LEAN_MS + 1;
    layer_fail_ok(&lf);
    puts("ok");
    return 0;
}
'''


class Model(unittest.TestCase):
    def test_no_endless_retry(self):
        with tempfile.TemporaryDirectory() as d:
            c, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
            c.write_text(MODEL)
            subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I", str(M), str(c),
                            str(M / "layer_fail_logic.c"), "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.strip()
            self.assertEqual(out, "ok")


class Presence(unittest.TestCase):
    def test_wrap_bounds_and_drops(self):
        fw = rd("flushwatch.c")
        self.assertIn("layer_fail_step(&s_lf, now / 1000)", fw)
        self.assertIn("mem_rescue_give();", fw)
        self.assertIn("bigbuf_trim_all();", fw)
        self.assertIn("vTaskDelay(1);", fw)
        self.assertIn("t->state = LV_DRAW_TASK_STATE_FINISHED;", fw)
        self.assertIn("if (src && src->draw_task_head) continue;", fw)   # a blend whose layer still draws: left
        self.assertIn("lv_draw_dispatch_request();", fw)
        self.assertIn('use_log("draw: no room for a %dx%d layer', fw)
        for inc in ('"src/draw/lv_draw_private.h"', '"layer_fail_logic.h"', '"mem_rescue.h"', '"bigbuf.h"', '"use_log.h"'):
            self.assertIn("#include " + inc, fw)
        self.assertIn('"flushwatch.c" "layer_fail_logic.c"', rd("CMakeLists.txt"))
        self.assertIn("-Wl,--wrap=lv_draw_layer_alloc_buf", rd("CMakeLists.txt"))


if __name__ == "__main__":
    unittest.main()
