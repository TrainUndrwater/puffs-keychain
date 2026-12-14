// Frame statistics for the perf meter (perf.c): no LVGL or ESP-IDF here, so the host
// tests compile it (tests/host/test_perf_meter.py). Times are microseconds.
#pragma once
#include <stdint.h>

typedef struct {
    int64_t t0;          // when the meter began
    int64_t first, last; // end of the first and of the newest frame (0: none yet)
    int64_t r0;          // start of the frame being rendered (0: none)
    int64_t rsum;        // render time, all frames
    int64_t flush_sum;   // time inside flush calls
    int32_t frames, rmax, r33, r50;   // frames; slowest render; renders over 33 and 50 ms
    int32_t g33, g50, gmax;           // gaps between frames over 33 and 50 ms; the longest
    uint32_t int_min;                 // least internal RAM free seen at a frame's end (bytes)
} perf_stats_t;

void perf_stats_reset(perf_stats_t *s, int64_t now);
void perf_stats_render_start(perf_stats_t *s, int64_t now);
void perf_stats_render_ready(perf_stats_t *s, int64_t now, uint32_t int_free);
void perf_stats_flush(perf_stats_t *s, int64_t us);
// one JSON object; returns its length (as snprintf)
int perf_stats_json(const perf_stats_t *s, const char *name, int span_ms, int cmd_ms, char *out, int cap);
