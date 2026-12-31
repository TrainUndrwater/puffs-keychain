// tear_meter_logic.h: the tear meter's sums (27 Dec, a counters-only build: how often could a frame tear, on every
// screen?). Pure arithmetic, no LVGL, no IDF: the host test compiles this file. board.c times each frame on its real
// numbers (first strip sent, frame done, the last TE pulse) and judges it with te_pace_safe_p; nothing waits for it.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "te_pace_logic.h"

#define TEAR_PANEL_H   466     // the panel's rows, top to bottom in its own scan order
#define TEAR_NO_PULSE  60000   // no TE pulse for this long (us): the frame can't be judged

// One frame's verdict: its rows y0..y1 went out over d_us, the first strip phase_us after the last TE pulse.
// 1 = at risk (the scan comes within TE_PACE_MARGIN rows of the write, or crosses it), 0 = safe, -1 = not judged
// (no pulse lately, no rows or no time)
static inline int tear_frame_risk(uint32_t phase_us, int d_us, int y0, int y1, int period_us)
{
    if (phase_us >= TEAR_NO_PULSE || period_us <= 0 || d_us <= 0 || y1 < y0) return -1;
    return te_pace_safe_p((int)(phase_us % (uint32_t)period_us), d_us, y0, y1, TEAR_PANEL_H, TE_PACE_MARGIN, period_us) ? 0 : 1;
}

// A movement's counts, summed frame by frame
typedef struct { uint32_t frames, judged, risk, waited; uint64_t rows, us; } tear_sum_t;

// add one frame (risk as tear_frame_risk gives it)
static inline void tear_sum_add(tear_sum_t *s, int rows, int d_us, int risk, bool waited)
{
    s->frames++;
    if (waited) s->waited++;
    if (risk < 0) return;
    s->judged++;
    if (risk) s->risk++;
    s->rows += (uint32_t)(rows > 0 ? rows : 0);
    s->us += (uint32_t)(d_us > 0 ? d_us : 0);
}
// k of n in whole percent, rounded (0 when n is 0)
static inline int tear_pct(uint32_t k, uint32_t n) { return n ? (int)((k * 100ull + n / 2) / n) : 0; }
// rows a frame, over the judged frames (0 when none): with us/row, the area drawn against the panel's own pace
static inline int tear_rows(const tear_sum_t *s) { return s->judged ? (int)((s->rows + s->judged / 2) / s->judged) : 0; }
// microseconds a row, over the judged frames (0 when none)
static inline int tear_us_row(const tear_sum_t *s) { return s->rows ? (int)(s->us / s->rows) : 0; }
