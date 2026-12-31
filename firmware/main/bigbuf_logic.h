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
    size_t mismatch_freed;  // pooled bytes freed by asks no pooled block fitted (bigpool_take_mismatch reads and clears)
} bigpool_pool_t;

void bigpool_init(bigpool_pool_t *p, bigpool_alloc_fn a, bigpool_free_fn f);
void *bigpool_get(bigpool_pool_t *p, size_t n, int64_t now_ms);
int bigpool_put(bigpool_pool_t *p, void *ptr, int64_t now_ms);           // 1: pooled; 0: freed (not one of ours, or NULL)
void bigpool_drop(bigpool_pool_t *p, void *ptr);                         // freed now, pooled or not
int bigpool_trim(bigpool_pool_t *p, int64_t now_ms, int max_age_ms);     // the pooled ones older than that freed; how many
size_t bigpool_pooled_bytes(const bigpool_pool_t *p);
size_t bigpool_take_mismatch(bigpool_pool_t *p);   // bytes the mismatched asks freed since the last call (for the log)
size_t bigpool_cap(const bigpool_pool_t *p, const void *ptr);   // what one of ours holds (0: not one of ours)
// PSRAM as a taker of big blocks sees it: the heap's free and largest, with the pooled blocks counted in
void bigpool_room(const bigpool_pool_t *p, size_t heap_free, size_t heap_largest, size_t *free_now, size_t *largest);
// An ask that would be served without a failed allocation (27 Dec: the face's fade asked for 288800 B with no
// such piece, each failure woke mem_rescue and gave its last-resort block away): a pooled block that serves it, else
// the heap's largest piece with spare left over
int bigpool_fits(const bigpool_pool_t *p, size_t n, size_t heap_largest, size_t spare);

// The face's two frame blocks (bigbuf.c, taken once at boot): reserved for good (27 Dec, Apple-style memory). No path
// frees them (the 3 s trim, a mismatched ask's clearing of the pool and mem_rescue's trim only touch the pool's spares).
// The face takes them for any frame size; anyone else only while the face lends them (arena_lend: Music, a clip,
// Gallery, an install...), or before the face has started. So after a lend nothing slips in before the face is back.
typedef struct { void *p[2]; uint8_t out[2]; uint8_t lent, face_on; uint8_t used[2], last; } bigfix_t;
int bigfix_of(const bigfix_t *f, const void *p);                // 0/1, -1: not one of the pair
void *bigfix_take(bigfix_t *f, size_t n, int face);              // a free one, or NULL (never allocates)
int bigfix_give(bigfix_t *f, const void *p);                     // 1: one of the pair, free again (never freed); 0: not
// The face's last picture stays in its lent block till a borrower takes that one (31 Dec): others get the other block first
void bigfix_keep(bigfix_t *f, const void *p);                    // it holds the face's picture (NULL: neither does)
int bigfix_kept(const bigfix_t *f, const void *p);               // 1: nobody had it since, and it's the face's again
void *bigfix_take_kept(bigfix_t *f, const void *p);              // the face takes that very block, or NULL
int bigfix_free_for(const bigfix_t *f, int face);                // free ones this taker may have
