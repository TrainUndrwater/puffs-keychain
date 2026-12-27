#include "batlog_tail.h"
#include <string.h>

void batlog_tail_add(char *ring, size_t cap, uint32_t *at, const char *line, size_t len)
{
    if (!ring || !cap || !at || !line) return;
    if (*at >= cap) *at = 0;   // (garbage after a cold start: the caller clears it, this only keeps it in range)
    for (size_t i = 0; i < len; i++) { ring[*at] = line[i]; *at = (*at + 1) % cap; }
}

size_t batlog_tail_read(const char *ring, size_t cap, uint32_t at, char *out, size_t out_cap)
{
    if (!ring || !cap || !out || !out_cap) return 0;
    if (at >= cap) at = 0;
    size_t n = 0, i = 0;
    // skip to the first whole line: past the first '\n' (the oldest line is cut where the newest overwrote it)
    if (ring[at]) {   // wrapped: the oldest line was cut where the newest overwrote it
        while (i < cap && ring[(at + i) % cap] != '\n') i++;
        i++;
    }
    for (; i < cap && n + 1 < out_cap; i++) {
        char c = ring[(at + i) % cap];
        if (!c) continue;   // never written
        out[n++] = c;
    }
    out[n] = 0;
    return n;
}
