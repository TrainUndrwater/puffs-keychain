// ptt_rec.c: a spoken question in pieces (ptt_rec.h)
#include "ptt_rec.h"
#include <string.h>

void ptt_rec_reset(ptt_rec_t *r, size_t max)
{
    size_t all = (size_t)PTT_PIECE * PTT_PIECES;
    atomic_store(&r->n, 0);
    r->max = max < all ? max : all;
    r->full = false;
}

bool ptt_rec_room(ptt_rec_t *r, ptt_alloc_t alloc)
{
    size_t n = atomic_load(&r->n);
    if (r->full || n >= r->max) return false;
    int16_t **p = &r->piece[n / PTT_PIECE];
    if (!*p && !(*p = alloc(PTT_PIECE * sizeof(int16_t)))) r->full = true;   // for good: never a hole in the middle
    return !r->full;
}

size_t ptt_rec_put(ptt_rec_t *r, const int16_t *s, size_t n, ptt_alloc_t alloc)
{
    size_t done = 0;
    while (done < n && ptt_rec_room(r, alloc)) {
        size_t at = atomic_load(&r->n), off = at % PTT_PIECE, k = n - done;
        if (k > PTT_PIECE - off) k = PTT_PIECE - off;
        if (k > r->max - at) k = r->max - at;
        memcpy(r->piece[at / PTT_PIECE] + off, s + done, k * sizeof(int16_t));
        atomic_store(&r->n, at + k);
        done += k;
    }
    return done;
}

const int16_t *ptt_rec_at(const ptt_rec_t *r, size_t at, size_t want, size_t *run)
{
    size_t n = r ? atomic_load(&r->n) : 0;
    *run = 0;
    if (at >= n) return NULL;
    size_t k = PTT_PIECE - at % PTT_PIECE;
    if (k > n - at) k = n - at;
    *run = k < want ? k : want;
    return r->piece[at / PTT_PIECE] + at % PTT_PIECE;
}

void ptt_rec_drop(ptt_rec_t *r, void (*drop)(void *))
{
    for (int i = 0; i < PTT_PIECES; i++) {
        if (r->piece[i]) drop(r->piece[i]);
        r->piece[i] = NULL;
    }
}
