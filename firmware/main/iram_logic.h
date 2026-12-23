#pragma once
// Internal RAM rules shared by the code that may take it (22 Dec 11:21 AM: free internal hit 6 KB in the minute a
// Mac-off call ended, a drawing landed and the camera player opened three times; aborts came near 7 KB before).
// Host-tested (tests/host/test_iram_low.py).
#include <stdbool.h>
#include <stddef.h>

#define IRAM_TRIP_KB      12      // the low point that logs what was running, once a boot
#define IRAM_LINE         112     // the use log keeps this much of a line, its 0 included
#define IRAM_JPEG_FLOOR   (32 * 1024)   // the JPEG decoder's tables stay internal only with this much left over
#define IRAM_BOUNCE_FLOOR (24 * 1024)   // the pal's card-read buffer, likewise
#define IRAM_FILEBUF_FLOOR (24 * 1024)  // a recording's write buffer, likewise

// n bytes may come from internal RAM: they fit in its largest block and floor bytes are still free after
bool iram_room(size_t free_now, size_t largest, size_t n, size_t floor);
// the tripwire: fires once, when the lowest free internal RAM went under IRAM_TRIP_KB
bool iram_trip_due(size_t low, bool fired);
// " name:value" onto a line of len characters if it stays under IRAM_LINE; the new length, or -1 when full
int iram_pack(char *line, int len, const char *name, unsigned value);
