#include "call_mem.h"
#include <stdio.h>
#include <string.h>

int call_mem_line(const call_mem_t *e, int n, char *out, size_t on)
{
    struct { const char *who; unsigned size, count; } t[CALL_MEM_N];
    int c = 0, said = 0;
    size_t k = 0;
    if (on) out[0] = 0;
    for (int i = 0; i < n && i < CALL_MEM_N; i++) {
        if (!e[i].p) continue;
        int j = 0;
        while (j < c && strncmp(t[j].who, e[i].who, sizeof(e[i].who))) j++;
        if (j == c) { t[c].who = e[i].who; t[c].size = t[c].count = 0; c++; }
        t[j].size += e[i].size;
        t[j].count++;
    }
    for (; said < c; said++) {
        int m = -1;
        for (int j = 0; j < c; j++) if (t[j].count && (m < 0 || t[j].size > t[m].size)) m = j;
        char one[40];
        int w = snprintf(one, sizeof(one), "%s%.11s %u.%uK/%u", said ? ", " : "", t[m].who, t[m].size / 1024, t[m].size % 1024 * 10 / 1024, t[m].count);
        if (w < 0 || k + (size_t)w >= on) break;
        memcpy(out + k, one, (size_t)w + 1);
        k += (size_t)w;
        t[m].count = 0;
    }
    return said;
}
