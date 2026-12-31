// Who had the two cores while something moved (29 Dec: Messages scrolls at 12-13 fps in a talk against 22 outside one, with the same
// area redrawn, so each picture takes nearly twice as long and nothing said why). ui_meas.c takes the counts at a
// measurement's begin and end: a "cores:" line after its fps line in a talk, and after every Messages scroll (to compare)
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CORE_LOAD_N 9          // the tasks named (core_load.c)
typedef struct { uint32_t us[CORE_LOAD_N], idle[2]; } core_load_t;   // FreeRTOS's run-time counters, us (they wrap)
extern const char *const CORE_LOAD_SAID[CORE_LOAD_N];

bool core_load_due(const char *name, bool talk);
// "cores: <name> <ms> ms; free 3/41%; screen 22, drawing 61, mic 35, ..., rest 10": % of ONE core each (200 in all); a
// name under 1% is left out. Its length, or 0 (too short to say)
int core_load_line(char *out, size_t n, const char *name, int ms, const core_load_t *a, const core_load_t *b);

void core_load_take(core_load_t *l);   // now (the LVGL task; no stack is read, so it takes microseconds, not a scan)
