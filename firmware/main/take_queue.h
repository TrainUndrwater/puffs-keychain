// Recordings made while Puffs still works on an earlier one (owner 20 Dec 6:57 PM: "press the voice record button at any
// point in time ... transcribed in order of which they were received"). Each is kept whole, first in, first out: main
// asks the next one once the one before it is answered. Plain C, host-tested (tests/host/test_take_queue.py).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "ptt_rec.h"

#define TAKE_MAX 4
typedef struct { ptt_rec_t *rec; size_t n; char about[24]; } take_t;
typedef struct { take_t t[TAKE_MAX]; int n; } take_queue_t;

static inline bool take_push(take_queue_t *q, ptt_rec_t *rec, size_t n, const char *about)
{
    if (q->n >= TAKE_MAX) return false;
    take_t *t = &q->t[q->n++];
    memset(t, 0, sizeof(*t));
    t->rec = rec;
    t->n = n;
    for (size_t i = 0; about && about[i] && i < sizeof(t->about) - 1; i++) t->about[i] = about[i];
    return true;
}
static inline bool take_pop(take_queue_t *q, take_t *out)
{
    if (!q->n) return false;
    *out = q->t[0];
    q->n--;
    memmove(q->t, q->t + 1, sizeof(q->t[0]) * (size_t)q->n);
    return true;
}
// How a recording ends: 1 send it, -1 drop it, 0 go on. pressed: the button again; closed: Messages swiped away.
static inline int take_end(int64_t ms, bool heard, uint32_t quiet_ms, bool pressed, bool closed)
{
    if (closed) return -1;
    if (pressed) return heard ? 1 : -1;
    if (heard && quiet_ms >= 1600) return 1;
    if (!heard && ms >= 15000) return -1;
    return ms >= 58000 ? (heard ? 1 : -1) : 0;
}
