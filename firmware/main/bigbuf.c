#include "bigbuf.h"
#include "bigbuf_logic.h"
#include <string.h>
#include <sys/lock.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"

static bigpool_pool_t s_pool;
static _lock_t s_lock;
static bool s_init;
static void *al(size_t n) { return heap_caps_aligned_alloc(16, n, MALLOC_CAP_SPIRAM); }
static void fr(void *p) { heap_caps_free(p); }
static int64_t ms(void) { return esp_timer_get_time() / 1000; }
static void take(void) { _lock_acquire(&s_lock); if (!s_init) { bigpool_init(&s_pool, al, fr); s_init = true; } }
static void give(void) { _lock_release(&s_lock); }

void *bigbuf_get(size_t n, bool zero)
{
    take();
    void *p = bigpool_get(&s_pool, n, ms());
    give();
    if (p && zero) memset(p, 0, n);
    return p;
}
void bigbuf_put(void *p) { if (!p) return; take(); bigpool_put(&s_pool, p, ms()); give(); }
void bigbuf_drop(void *p) { if (!p) return; take(); bigpool_drop(&s_pool, p); give(); }
void bigbuf_trim(void) { take(); bigpool_trim(&s_pool, ms(), BB_HOLD_MS); give(); }
void bigbuf_trim_all(void) { take(); bigpool_trim(&s_pool, ms(), 0); give(); }
size_t bigbuf_pooled(void) { take(); size_t n = bigpool_pooled_bytes(&s_pool); give(); return n; }
void bigbuf_room(size_t *free_now, size_t *largest)
{
    take();
    bigpool_room(&s_pool, heap_caps_get_free_size(MALLOC_CAP_SPIRAM), heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), free_now, largest);
    give();
}
