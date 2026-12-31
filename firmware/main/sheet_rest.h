// sheet_rest.h: the one rule by which every sheet comes to rest (no LVGL: tests/host/test_sheets_rest.py runs it).
// A sheet is fully open or fully shut unless a finger or a spring has it. When neither does (the let-go went to a screen
// that came up meanwhile, the chip slept or was reset under the finger, a spring's place was taken), it is let go here, to
// its nearer end. 31 Dec: Music opened by itself under Now as it came down, Now never heard the lift and stood half way.
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const char *name;
    float (*at)(void);          // 0 shut .. 1 open
    bool (*loose)(void);        // neither shut nor landed open, and no spring has it (a finger isn't asked here)
    void (*finish)(bool open);  // on its way to that end, by its own spring
} sheet_t;
#define SHEET_LOST_MS 100       // longer than any reader takes to see the lift (10 ms ticks)

// every main loop pass, display lock held. since: when nothing held the first loose one, 0 none. Returns the sheet let go, or NULL
static inline const sheet_t *sheets_rest(const sheet_t *s, int n, bool finger, int64_t now_ms, int64_t *since)
{
    int k = 0;
    while (k < n && !s[k].loose()) k++;
    if (finger || k == n) { *since = 0; return NULL; }
    if (!*since) *since = now_ms;
    if (now_ms - *since < SHEET_LOST_MS) return NULL;
    *since = 0;
    s[k].finish(s[k].at() > 0.5f);
    return &s[k];
}
