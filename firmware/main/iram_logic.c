#include "iram_logic.h"
#include <stdio.h>
#include <string.h>

bool iram_room(size_t free_now, size_t largest, size_t n, size_t floor)
{
    return n <= largest && free_now >= n && free_now - n >= floor;
}

bool iram_trip_due(size_t low, bool fired)
{
    return !fired && low < (size_t)IRAM_TRIP_KB * 1024;
}

int iram_pack(char *line, int len, const char *name, unsigned value)
{
    char add[40];
    int k = snprintf(add, sizeof(add), " %.24s:%u", name ? name : "?", value);
    if (k <= 0 || len < 0 || len + k >= IRAM_LINE) return -1;
    memcpy(line + len, add, (size_t)k + 1);
    return len + k;
}
