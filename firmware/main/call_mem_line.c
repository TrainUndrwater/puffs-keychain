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

bool call_mem_big(const call_mem_t *e, const unsigned pc[][CALL_MEM_PC], int n, int k, char *out, size_t on)
{
    for (int i = 0; i < n; i++) {
        int over = 0;                    // how many go before it: bigger, or as big and earlier in the list
        if (!e[i].p) continue;
        for (int j = 0; j < n; j++) over += e[j].p && (e[j].size > e[i].size || (e[j].size == e[i].size && j < i));
        if (over != k) continue;
        int w = snprintf(out, on, "%u.%uK %.11s", e[i].size / 1024, e[i].size % 1024 * 10 / 1024, e[i].who);
        for (int c = 0; c < CALL_MEM_PC && pc[i][c] && w > 0 && (size_t)w + 10 < on; c++) w += snprintf(out + w, on - (size_t)w, " %x", pc[i][c]);
        return true;
    }
    return false;
}
