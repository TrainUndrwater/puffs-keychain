// The big PSRAM blocks (~430 KB: the face's two frames, a camera clip's two, the Alerts picture) are handed
// on as they are instead of freed and allocated again
// A block let go
// waits in the pool for the next taker of about its size; one nobody takes is freed after BB_HOLD_MS.
// Pure logic (the allocator passed in), so the host tests run it.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define BB_SIZE    ((size_t)466 * 466 * 2 + 16)   // a 466 px RGB565 frame and the decoder's 16-byte slack
#define BB_MIN     ((size_t)256 * 1024)           // smaller asks are plain allocations
#define BB_ROUND   ((size_t)64 * 1024)            // a new block of about a frame is made a whole frame (a 464 px clip's fits it)
#define BB_LEND    ((size_t)160 * 1024)           // a pooled block serves asks up to this much smaller: a wide face (466x320)
                                                  // takes the clip's blocks back, 136 KB each unused while held, so the
                                                  // largest block stays up (model, 10 rounds: 901 KB kept, 609 without)
#define BB_N       8
#define BB_HOLD_MS 3000    // a face back after a clip takes ~250 ms; apps opening want the room soon after

typedef void *(*bigpool_alloc_fn)(size_t n);
typedef void (*bigpool_free_fn)(void *p);
typedef struct { void *p; size_t cap; uint8_t pooled; int64_t since; } bigpool_entry_t;
typedef struct {
    bigpool_entry_t e[BB_N];
    bigpool_alloc_fn alloc;
    bigpool_free_fn free;
    unsigned hits, fresh;   // asks served from the pool, and new blocks
} bigpool_pool_t;

void bigpool_init(bigpool_pool_t *p, bigpool_alloc_fn a, bigpool_free_fn f);
void *bigpool_get(bigpool_pool_t *p, size_t n, int64_t now_ms);
int bigpool_put(bigpool_pool_t *p, void *ptr, int64_t now_ms);           // 1: pooled; 0: freed (not one of ours, or NULL)
void bigpool_drop(bigpool_pool_t *p, void *ptr);                         // freed now, pooled or not
int bigpool_trim(bigpool_pool_t *p, int64_t now_ms, int max_age_ms);     // the pooled ones older than that freed; how many
size_t bigpool_pooled_bytes(const bigpool_pool_t *p);
// PSRAM as a taker of big blocks sees it: the heap's free and largest, with the pooled blocks counted in
void bigpool_room(const bigpool_pool_t *p, size_t heap_free, size_t heap_largest, size_t *free_now, size_t *largest);
