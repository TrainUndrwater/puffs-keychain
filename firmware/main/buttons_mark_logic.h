// buttons_mark_logic.h: a button that marks a moment (Force's Teach): only a press after MARK_REST_US of quiet counts, so neither a
// press's bounce nor the let-go's makes a second one. Host-tested
#pragma once
#include <stdbool.h>
#include <stdint.h>
#define MARK_REST_US 50000
typedef struct { int64_t edge, at; unsigned n; } mark_t;   // the last edge; the last mark's time; how many
static inline void mark_edge(mark_t *m, bool down, int64_t us)
{
    if (down && (!m->edge || us - m->edge > MARK_REST_US)) { m->at = us; m->n++; }
    m->edge = us;
}
