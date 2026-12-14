// te_pace_logic.h: when may a frame's write to the panel start, so the panel's own scan never
// crosses it (no tear)? Pure arithmetic, no LVGL, no IDF: the host test compiles this file.
//
// The panel reads its memory top to bottom once per TE period (16.7 ms). We write rows y0..y1
// top to bottom over d microseconds. A tear is the scan line passing the write line (or the
// write line passing the scan line) while we write. Started phi microseconds after a TE pulse,
// the write is safe when, within every scan pass it overlaps, the scan stays on one side of it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define TE_PERIOD_US 16667

// rows * 1000 of the scan line minus the write line at time t (microseconds after the pulse that
// started scan pass `pass`), for a write of rows y0..y1 begun at phi and lasting d
static inline int64_t te_pace_gap(int64_t t, int pass, int phi, int d, int y0, int y1, int h)
{
    int64_t scan = (t - (int64_t)pass * TE_PERIOD_US) * h * 1000 / TE_PERIOD_US;
    int64_t wr = (int64_t)y0 * 1000 + (t - phi) * (y1 - y0 + 1) * 1000 / d;
    return scan - wr;
}

static inline bool te_pace_safe(int phi, int d, int y0, int y1, int h, int margin_rows)
{
    if (d <= 0 || h <= 0 || y1 < y0) return true;
    int64_t end = (int64_t)phi + d, m = (int64_t)margin_rows * 1000;
    for (int pass = phi / TE_PERIOD_US; (int64_t)pass * TE_PERIOD_US < end; pass++) {
        int64_t a = (int64_t)pass * TE_PERIOD_US, b = a + TE_PERIOD_US - 1;
        if (a < phi) a = phi;
        if (b > end) b = end;
        int64_t ga = te_pace_gap(a, pass, phi, d, y0, y1, h), gb = te_pace_gap(b, pass, phi, d, y0, y1, h);
        if (ga > -m && ga < m) return false;   // too close at one end
        if (gb > -m && gb < m) return false;
        if ((ga < 0) != (gb < 0)) return false;   // the lines cross inside this pass
    }
    return true;
}

// how long to hold the first strip (microseconds, 0 = send now), `phase` microseconds after the
// last TE pulse. No safe start within one period (the write is too slow): 0, don't wait for nothing.
static inline int te_pace_wait_us(int phase, int d, int y0, int y1, int h, int margin_rows)
{
    for (int k = 0; k < TE_PERIOD_US; k += 500)
        if (te_pace_safe((phase + k) % TE_PERIOD_US, d, y0, y1, h, margin_rows)) return k;
    return 0;
}
