#include "psram_top.h"
#include "psram_top_logic.h"
#include <stdatomic.h>
#include <stdint.h>
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static _Atomic(TaskHandle_t) s_filling;   // the task whose filler is out now (a few microseconds)

typedef struct { size_t min; uintptr_t at; size_t size; } top_t;
// the walk holds the heap's lock: nothing here allocates or logs
static bool top_cb(walker_heap_into_t heap, walker_block_info_t b, void *user)
{
    (void)heap;
    top_t *t = user;
    if (!b.used && b.size >= t->min && (uintptr_t)b.ptr > t->at) { t->at = (uintptr_t)b.ptr; t->size = b.size; }
    return true;
}

void *psram_top_alloc(size_t n)
{
    top_t t = { .min = psram_top_round(n + PSRAM_TOP_PAD) };   // (a block just its size: a plain ask, which fits it there)
    heap_caps_walk(MALLOC_CAP_SPIRAM, top_cb, &t);
    psram_top_plan_t plan = t.at ? psram_top_plan(t.size, n) : (psram_top_plan_t){ 0, n };
    if (!plan.fill) return heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    atomic_store(&s_filling, xTaskGetCurrentTaskHandle());
    void *f = heap_caps_malloc(plan.fill, MALLOC_CAP_SPIRAM);
    atomic_store(&s_filling, NULL);
    // another task took from that block meanwhile, or another block of its size came first: a plain ask
    bool there = f && (uintptr_t)f >= t.at && (uintptr_t)f < t.at + PSRAM_TOP_PAD;
    void *p = there ? heap_caps_malloc(plan.ask, MALLOC_CAP_SPIRAM) : NULL;
    heap_caps_free(f);
    // the plan asks for the whole tail after the filler (up to 1/32 of the block's size more: 27 Dec audit, the call's
    // 64 KB piece held 100 KB, 38 KB held 58): trimmed back to n in place (TLSF shrinks where it is, the rest goes
    // back free, above the piece)
    if (p && plan.ask > n) {
        void *q = heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM);
        if (q) p = q;
    }
    return p ? p : heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
}

bool psram_top_filling(void) { return atomic_load(&s_filling) == xTaskGetCurrentTaskHandle(); }

void *psram_malloc_if_room(size_t n, size_t spare)
{
    if (!n || heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < n + spare) return NULL;
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
}
