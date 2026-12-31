#include "psram_top.h"
#include "psram_top_logic.h"
#include "psram_top_take.h"
#include <stdint.h>
#include "esp_heap_caps.h"
#include "heap_private.h"   // find_containing_heap (CMakeLists.txt: the heap component's own folder)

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
    heap_t *h = find_containing_heap((void *)t.at);
    void *p = h ? psram_top_take(h->heap, t.at, &plan, n) : NULL;
    return p ? p : heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
}

void *psram_malloc_if_room(size_t n, size_t spare)
{
    if (!n || heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < n + spare) return NULL;
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
}
