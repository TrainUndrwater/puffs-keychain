#include "psram_top_take.h"

// the heap's own lock, a spinlock its task may take again (IDF heap: multi_heap_internal.h, not a public header)
void multi_heap_internal_lock(multi_heap_handle_t heap);
void multi_heap_internal_unlock(multi_heap_handle_t heap);

void *psram_top_take(multi_heap_handle_t h, uintptr_t at, const psram_top_plan_t *plan, size_t n)
{
    multi_heap_internal_lock(h);
    size_t low = multi_heap_reset_minimum_free_bytes(h);   // the filler isn't use: the lowest free is put back below
    void *f = multi_heap_malloc(h, plan->fill);
    // another task took from that block since the walk, or another block of its size came first: NULL
    bool there = f && (uintptr_t)f >= at && (uintptr_t)f < at + PSRAM_TOP_PAD;
    void *p = there ? multi_heap_malloc(h, plan->ask) : NULL;
    if (f) multi_heap_free(h, f);
    // the plan asks for the whole tail after the filler (up to 1/32 of the block's size more: 27 Dec audit, the call's
    // 64 KB piece held 100 KB, 38 KB held 58): trimmed back to n in place (TLSF shrinks where it is, the rest goes
    // back free, above the piece)
    if (p && plan->ask > n) {
        void *q = multi_heap_realloc(h, p, n);
        if (q) p = q;
    }
    multi_heap_reset_minimum_free_bytes(h);
    multi_heap_restore_minimum_free_bytes(h, low);         // the lower of what it was and what's free with the piece out
    multi_heap_internal_unlock(h);
    return p;
}
