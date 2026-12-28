#pragma once
// A layer LVGL can't get a buffer for (27 Dec 16:56: Gallery closed with PSRAM's largest piece 32 KB, then 20 s
// frozen in 'screen' and a restart). LVGL 9.4 keeps such a draw task and dispatches it again at once, forever:
// lv_refr.c's draw_buf_flush loops "while (layer->draw_task_head)", lv_draw_sw.c's dispatch skipping the task each
// time its layer buffer comes back NULL, all of it holding the display lock. flushwatch.c's wrap of
// lv_draw_layer_alloc_buf asks this what to do on each miss:
//  - the first miss of a run: free what can go (the last-resort block, the frame pool's spares) and ask once more
//  - then wait a tick each time (other tasks run, things get freed) for up to LAYER_FAIL_GIVEUP_MS
//  - then drop the layer's drawing (its tasks marked done: the layer is blended as empty, nothing drawn there)
// Once one was dropped, another miss within LAYER_FAIL_LEAN_MS is dropped at once: a run of frames low on room
// costs one wait, not one each. A success ends the run. Pure: tests/host/test_layer_fail.py
#include <stdint.h>

#define LAYER_FAIL_GIVEUP_MS 300
#define LAYER_FAIL_LEAN_MS   2000

enum { LAYER_FAIL_FREE_RETRY, LAYER_FAIL_WAIT, LAYER_FAIL_DROP };
typedef struct { int64_t since, dropped_at; uint32_t misses, drops; } layer_fail_t;   // since, dropped_at: -1 none
#define LAYER_FAIL_INIT { -1, -1, 0, 0 }

int layer_fail_step(layer_fail_t *s, int64_t now_ms);   // a miss: what to do
void layer_fail_ok(layer_fail_t *s);                    // a buffer was had: the run is over
