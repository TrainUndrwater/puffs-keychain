#include "bigbuf.h"
#include "bigbuf_logic.h"
#include <string.h>
#include <sys/lock.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "use_log.h"

static bigpool_pool_t s_pool;
static _lock_t s_lock;
static bool s_init;
static void *al(size_t n) { return heap_caps_aligned_alloc(16, n, MALLOC_CAP_SPIRAM); }
static void fr(void *p) { heap_caps_free(p); }
static bigfix_t s_fx;      // the face's two frame blocks (BB_SIZE), never freed (bigbuf_logic.h)
static int64_t ms(void) { return esp_timer_get_time() / 1000; }
static void take(void) { _lock_acquire(&s_lock); if (!s_init) { bigpool_init(&s_pool, al, fr); s_init = true; } }
static void give(void) { _lock_release(&s_lock); }

// Which path gave a pooled spare back to the heap, and how much (28 Dec): the 3 s trim, an ask no pooled block fitted,
// or a rescue (bigbuf_trim_all: mem_rescue and the other room-before-giving-up callers). Outside the pool's lock
static void said(const char *why, size_t bytes)
{
    if (bytes) use_log("bigbuf: spare freed by %s %u KB", why, (unsigned)(bytes / 1024));
}
void bigbuf_fixed_init(void)
{
    take();
    for (int i = 0; i < 2; i++) if (!s_fx.p[i]) s_fx.p[i] = al(BB_SIZE);
    give();
}
int bigbuf_fixed_free(void) { take(); int n = bigfix_free_for(&s_fx, 0); give(); return n; }
void bigbuf_fixed_lend(bool on) { take(); s_fx.lent = on; give(); }
void *bigbuf_get(size_t n, bool zero)
{
    take();
    void *p = bigfix_take(&s_fx, n, 0);
    if (!p) p = bigpool_get(&s_pool, n, ms());
    size_t mis = bigpool_take_mismatch(&s_pool);
    give();
    said("mismatch", mis);
    if (p && zero) memset(p, 0, n);
    return p;
}
// The face's own ask: its two blocks first, whatever its size; the pool only when pool_ok (boot, a re-size, or a
// borrower still holding one past the wait), so a lend's end never leaves the face in a fresh block beside a free pair
void *bigbuf_face_get(size_t n, bool zero, bool pool_ok)
{
    take();
    void *p = bigfix_take(&s_fx, n, 1);
    if (!p && pool_ok) p = bigpool_get(&s_pool, n, ms());
    size_t mis = bigpool_take_mismatch(&s_pool);
    give();
    said("mismatch", mis);
    if (p && zero) memset(p, 0, n);
    return p;
}
void bigbuf_face_keep(const void *p) { take(); bigfix_keep(&s_fx, p); give(); }
bool bigbuf_face_kept(const void *p) { take(); bool k = bigfix_kept(&s_fx, p); give(); return k; }
void *bigbuf_face_take_kept(const void *p) { take(); void *b = bigfix_take_kept(&s_fx, p); give(); return b; }
// 28 Dec: a clip closed mid-frame, its decoder's block came back ~100 ms later and the face, asleep between two
// tries, was home 0.35 s after the close instead of 0.1. A block back while nothing lends the pair wakes the face
static void (*s_on_back)(void);
void bigbuf_fixed_on_back(void (*fn)(void)) { s_on_back = fn; }
static void back(void *p, bool drop)
{
    if (!p) return;
    take();
    bool fixed = bigfix_give(&s_fx, p), owed = fixed && !s_fx.lent;
    if (!fixed && drop) bigpool_drop(&s_pool, p);
    else if (!fixed) bigpool_put(&s_pool, p, ms());
    give();
    if (owed && s_on_back) s_on_back();
}
void bigbuf_put(void *p) { back(p, false); }
void bigbuf_drop(void *p) { back(p, true); }
static size_t trim(int age_ms)   // pool spares only: the face's pair is never in the pool
{
    take();
    size_t was = bigpool_pooled_bytes(&s_pool);
    bigpool_trim(&s_pool, ms(), age_ms);
    size_t n = was - bigpool_pooled_bytes(&s_pool);
    give();
    return n;
}
void bigbuf_trim(void) { said("trim", trim(BB_HOLD_MS)); }
void bigbuf_trim_all(void) { said("rescue", trim(0)); }
size_t bigbuf_cap(const void *p) { take(); size_t n = bigfix_of(&s_fx, p) >= 0 ? BB_SIZE : bigpool_cap(&s_pool, p); give(); return n; }
size_t bigbuf_pooled(void) { take(); size_t n = bigpool_pooled_bytes(&s_pool); give(); return n; }
// The fade's ask (27 Dec): taken only if it fits now, never a failed allocation (that trips mem_rescue)
void *bigbuf_get_if_room(size_t n, size_t spare)
{
    take();
    void *p = bigfix_take(&s_fx, n, 0);
    if (!p && bigpool_fits(&s_pool, n, heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), spare)) p = bigpool_get(&s_pool, n, ms());
    size_t mis = bigpool_take_mismatch(&s_pool);
    give();
    said("mismatch", mis);
    return p;
}
void bigbuf_room(size_t *free_now, size_t *largest)
{
    take();
    bigpool_room(&s_pool, heap_caps_get_free_size(MALLOC_CAP_SPIRAM), heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), free_now, largest);
    int k = bigfix_free_for(&s_fx, 0);   // the face's pair only while lent (or before the face starts)
    if (k && free_now) *free_now += (size_t)k * BB_SIZE;
    if (k && largest && *largest < BB_SIZE) *largest = BB_SIZE;
    give();
}

// The calls of the single kept block (5597c2d) now take a frame block like any frame-sized bigbuf_get: one name each
void bigbuf_reserve_init(void) { bigbuf_fixed_init(); }
void *bigbuf_get_pic(size_t n, bool zero) { return bigbuf_get(n, zero); }
void bigbuf_room_pic(size_t *free_now, size_t *largest) { bigbuf_room(free_now, largest); }
bool bigbuf_is_fixed(const void *p) { take(); bool f = p && bigfix_of(&s_fx, p) >= 0; give(); return f; }
bool bigbuf_reserved_free(void) { return bigbuf_fixed_free() > 0; }
