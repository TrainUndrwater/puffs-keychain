#include "psram_top_logic.h"

static size_t granule(size_t n)   // TLSF's round-up step at n: 1/32 of n's power of two (sl_index_count_log2 5)
{
    int fl = 0;
    while (fl < (int)(sizeof(size_t) * 8 - 1) && (n >> (fl + 1))) fl++;
    return fl > 5 ? (size_t)1 << (fl - 5) : 4;
}

size_t psram_top_round(size_t n)
{
    size_t g = granule(n);
    return (n + g - 1) & ~(g - 1);
}

psram_top_plan_t psram_top_plan(size_t block, size_t n)
{
    psram_top_plan_t p = { 0, n };
    size_t need = psram_top_round(n + PSRAM_TOP_PAD);   // all the piece can take, headers included
    if (!n || block < need + PSRAM_TOP_SPARE) return p;
    size_t t = block - need - PSRAM_TOP_PAD - PSRAM_TOP_HDR;
    size_t b = t & ~(granule(t) - 1);   // on a list's start: the heap's rounding takes the filler no higher
    if (b <= 2 * PSRAM_TOP_PAD) return p;
    size_t tail = block - b - PSRAM_TOP_HDR;   // left after the filler: the piece asks for all of it it can
    size_t a = tail & ~(granule(tail) - 1);
    p.fill = b - PSRAM_TOP_PAD;   // its headers round it back up to b, never past
    p.ask = a > n + PSRAM_TOP_PAD ? a - PSRAM_TOP_PAD : n;
    return p;
}
