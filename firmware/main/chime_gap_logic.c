#include "chime_gap_logic.h"

void chime_gap_piece(chime_gap_t *g, uint32_t empty_bufs)
{
    if (g->pieces > 0 && empty_bufs) {   // (before the first piece the idle queue overflows all along: not a gap)
        g->gaps++;
        if (empty_bufs > g->worst_bufs) g->worst_bufs = empty_bufs;
    }
    g->pieces++;
}

int chime_gap_worst_ms(const chime_gap_t *g, uint32_t buf_bytes, int rate)
{
    if (rate <= 0) return 0;
    return (int)((uint64_t)g->worst_bufs * (buf_bytes / 4) * 1000 / (uint32_t)rate);
}

int chime_cushion_samples(int n, int rate, int cushion_ms)
{
    int c = (int)((int64_t)rate * cushion_ms / 1000);
    return c < n ? c : n;
}
