#include "bigbuf_logic.h"
#include <string.h>

void bigpool_init(bigpool_pool_t *p, bigpool_alloc_fn a, bigpool_free_fn f)
{
    memset(p, 0, sizeof(*p));
    p->alloc = a;
    p->free = f;
}
static void drop(bigpool_pool_t *p, bigpool_entry_t *e)
{
    p->free(e->p);
    memset(e, 0, sizeof(*e));
}
void *bigpool_get(bigpool_pool_t *p, size_t n, int64_t now_ms)
{
    (void)now_ms;
    if (n < BB_MIN || n > BB_SIZE) return p->alloc(n);
    bigpool_entry_t *best = NULL;
    for (int i = 0; i < BB_N; i++) {   // the pooled block nearest its size
        bigpool_entry_t *e = &p->e[i];
        if (e->p && e->pooled && e->cap >= n && e->cap - n <= BB_LEND && (!best || e->cap < best->cap)) best = e;
    }
    if (best) { best->pooled = 0; p->hits++; return best->p; }
    for (int i = 0; i < BB_N; i++)   // pooled ones that don't fit this ask: their room first
        if (p->e[i].p && p->e[i].pooled) drop(p, &p->e[i]);
    size_t cap = BB_SIZE - n <= BB_ROUND ? BB_SIZE : n;   // about a frame: a whole frame, so any taker fits it later
    void *q = p->alloc(cap);
    if (!q && cap != n) q = p->alloc(cap = n);
    if (!q) return NULL;
    p->fresh++;
    for (int i = 0; i < BB_N; i++)
        if (!p->e[i].p) { p->e[i] = (bigpool_entry_t){ .p = q, .cap = cap, .pooled = 0, .since = 0 }; return q; }
    return q;   // more than BB_N out at once: an ordinary block (freed at its put)
}
int bigpool_put(bigpool_pool_t *p, void *ptr, int64_t now_ms)
{
    if (!ptr) return 0;
    for (int i = 0; i < BB_N; i++)
        if (p->e[i].p == ptr) {
            if (p->e[i].pooled) return 1;   // put twice: once is enough
            p->e[i].pooled = 1;
            p->e[i].since = now_ms;
            return 1;
        }
    p->free(ptr);
    return 0;
}
void bigpool_drop(bigpool_pool_t *p, void *ptr)
{
    if (!ptr) return;
    for (int i = 0; i < BB_N; i++) if (p->e[i].p == ptr) { drop(p, &p->e[i]); return; }
    p->free(ptr);
}
int bigpool_trim(bigpool_pool_t *p, int64_t now_ms, int max_age_ms)
{
    int n = 0;
    for (int i = 0; i < BB_N; i++)
        if (p->e[i].p && p->e[i].pooled && now_ms - p->e[i].since >= max_age_ms) { drop(p, &p->e[i]); n++; }
    return n;
}
size_t bigpool_pooled_bytes(const bigpool_pool_t *p)
{
    size_t s = 0;
    for (int i = 0; i < BB_N; i++) if (p->e[i].p && p->e[i].pooled) s += p->e[i].cap;
    return s;
}
void bigpool_room(const bigpool_pool_t *p, size_t heap_free, size_t heap_largest, size_t *free_now, size_t *largest)
{
    size_t f = heap_free, l = heap_largest;
    for (int i = 0; i < BB_N; i++)
        if (p->e[i].p && p->e[i].pooled) { f += p->e[i].cap; if (p->e[i].cap > l) l = p->e[i].cap; }
    if (free_now) *free_now = f;
    if (largest) *largest = l;
}
