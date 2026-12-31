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
        if (p->e[i].p && p->e[i].pooled) { p->mismatch_freed += p->e[i].cap; drop(p, &p->e[i]); }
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
size_t bigpool_cap(const bigpool_pool_t *p, const void *ptr)
{
    for (int i = 0; ptr && i < BB_N; i++) if (p->e[i].p == ptr) return p->e[i].cap;
    return 0;
}
size_t bigpool_take_mismatch(bigpool_pool_t *p) { size_t n = p->mismatch_freed; p->mismatch_freed = 0; return n; }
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
int bigpool_fits(const bigpool_pool_t *p, size_t n, size_t heap_largest, size_t spare)
{
    if (n >= BB_MIN && n <= BB_SIZE)
        for (int i = 0; i < BB_N; i++)   // as bigpool_get picks
            if (p->e[i].p && p->e[i].pooled && p->e[i].cap >= n && p->e[i].cap - n <= BB_LEND) return 1;
    return heap_largest >= n + spare;   // (spare >= BB_ROUND: a round-up to a whole frame fits too, no failed first try)
}

int bigfix_of(const bigfix_t *f, const void *p)
{
    for (int i = 0; p && i < 2; i++) if (p == f->p[i]) return i;
    return -1;
}
static int may(const bigfix_t *f, size_t n, int face)
{
    if (n > BB_SIZE) return 0;
    if (face) return n > 0;
    return n >= BB_MIN && (f->lent || !f->face_on);
}
void *bigfix_take(bigfix_t *f, size_t n, int face)
{
    if (!may(f, n, face)) return NULL;
    for (int k = 0; k < 2; k++) {
        int i = !face && f->last == 1 ? 1 - k : k;   // the one with the face's picture last
        if (f->p[i] && !f->out[i]) {
            f->out[i] = 1;
            if (face) f->face_on = 1;
            else f->used[i] = 1;
            return f->p[i];
        }
    }
    return NULL;
}
void bigfix_keep(bigfix_t *f, const void *p)
{
    int i = bigfix_of(f, p);
    f->last = (uint8_t)(i + 1);
    if (i >= 0) f->used[i] = 0;
}
int bigfix_kept(const bigfix_t *f, const void *p)
{
    int i = bigfix_of(f, p);
    return i >= 0 && f->last == i + 1 && !f->used[i] && !f->out[i] && !f->lent;
}
void *bigfix_take_kept(bigfix_t *f, const void *p)
{
    if (!bigfix_kept(f, p)) return NULL;
    int i = bigfix_of(f, p);
    f->out[i] = f->face_on = 1;
    return f->p[i];
}
int bigfix_give(bigfix_t *f, const void *p)
{
    int i = bigfix_of(f, p);
    if (i < 0) return 0;
    f->out[i] = 0;
    return 1;
}
int bigfix_free_for(const bigfix_t *f, int face)
{
    if (!face && f->face_on && !f->lent) return 0;
    int n = 0;
    for (int i = 0; i < 2; i++) n += f->p[i] && !f->out[i];
    return n;
}
