// te_pace_logic.h: when may a frame's write to the panel start, so the panel's own scan never
// crosses it (no tear)? Pure arithmetic, no LVGL, no IDF: the host test compiles this file.
//
// The panel reads its memory top to bottom once per TE period (~16.7 ms). We write rows y0..y1
// top to bottom over d microseconds. A tear is the scan line passing the write line (or the
// write line passing the scan line) while we write. Started phi microseconds after a TE pulse,
// the write is safe when, within every scan pass it overlaps, the scan stays on one side of it.
// The write goes in strips (CONFIG_PUFFS_LCD_BUF_LINES rows, 40 since 28 Dec, sent in ~0.9 ms; 48 in
// ~1.1 ms before, then the next one drawn), so it runs up to a strip ahead of the straight line d
// draws: the margin (27 Dec, TE_PACE_MARGIN 32; it was 12) keeps a strip's burst behind a scan that
// started just ahead of it (the scan moves ~26 rows per 40-row burst; ~31 per 48-row one). d comes from
// the learned microseconds a row, so the strip height itself is not an input here.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define TE_PERIOD_US 16667   // 60 Hz until pulses say otherwise (board.c learns it)
#define TE_PACE_MARGIN 32    // rows kept between the scan and our write
#define TE_PACE_STEP_US 250  // the hold is searched in these steps (~7 rows of scan)
#define TE_BUSY_MAX_US 1000  // the hold's last part, busy-waited for precision: never more than this

// rows * 1000 of the scan line minus the write line at time t (microseconds after the pulse that
// started scan pass `pass`), for a write of rows y0..y1 begun at phi and lasting d
static inline int64_t te_pace_gap_p(int64_t t, int pass, int phi, int d, int y0, int y1, int h, int period)
{
    int64_t scan = (t - (int64_t)pass * period) * h * 1000 / period;
    int64_t wr = (int64_t)y0 * 1000 + (t - phi) * (y1 - y0 + 1) * 1000 / d;
    return scan - wr;
}
static inline int64_t te_pace_gap(int64_t t, int pass, int phi, int d, int y0, int y1, int h)
{
    return te_pace_gap_p(t, pass, phi, d, y0, y1, h, TE_PERIOD_US);
}

static inline bool te_pace_safe_p(int phi, int d, int y0, int y1, int h, int margin_rows, int period)
{
    if (d <= 0 || h <= 0 || y1 < y0 || period <= 0) return true;
    int64_t end = (int64_t)phi + d, m = (int64_t)margin_rows * 1000;
    for (int pass = phi / period; (int64_t)pass * period < end; pass++) {
        int64_t a = (int64_t)pass * period, b = a + period - 1;
        if (a < phi) a = phi;
        if (b > end) b = end;
        int64_t ga = te_pace_gap_p(a, pass, phi, d, y0, y1, h, period), gb = te_pace_gap_p(b, pass, phi, d, y0, y1, h, period);
        if (ga > -m && ga < m) return false;   // too close at one end
        if (gb > -m && gb < m) return false;
        if ((ga < 0) != (gb < 0)) return false;   // the lines cross inside this pass
    }
    return true;
}
static inline bool te_pace_safe(int phi, int d, int y0, int y1, int h, int margin_rows)
{
    return te_pace_safe_p(phi, d, y0, y1, h, margin_rows, TE_PERIOD_US);
}

// how long to hold the first strip (microseconds, 0 = send now), `phase` microseconds after the
// last TE pulse. No safe start within one period (the write is too slow): 0, don't wait for nothing.
static inline int te_pace_wait_us_p(int phase, int d, int y0, int y1, int h, int margin_rows, int period)
{
    for (int k = 0; k < period; k += TE_PACE_STEP_US)
        if (te_pace_safe_p((phase + k) % period, d, y0, y1, h, margin_rows, period)) return k;
    return 0;
}
static inline int te_pace_wait_us(int phase, int d, int y0, int y1, int h, int margin_rows)
{
    return te_pace_wait_us_p(phase, d, y0, y1, h, margin_rows, TE_PERIOD_US);
}

// waiting out a hold of `left_us` more: sleep a tick while more than TE_BUSY_MAX_US is left (a tick
// sleep ends at the next 1 ms boundary, so up to 1 ms early or late), then busy-wait the rest
static inline bool te_pace_sleep_tick(int left_us) { return left_us > TE_BUSY_MAX_US; }

// the learned panel period from one pulse to the next (only plausible ones: 40 to 83 Hz; a missed
// pulse, ~2 periods, is left out)
static inline int te_pace_period(int old_us, int dt_us)
{
    if (dt_us < 12000 || dt_us > 25000) return old_us;
    return (old_us * 7 + dt_us) / 8;
}

// the share of considered face frames too slow to ever be safe, in percent (over 5: not working)
static inline int te_pace_slow_pct(unsigned held, unsigned at_once, unsigned too_slow)
{
    unsigned n = held + at_once + too_slow;
    return n ? (int)((too_slow * 100 + n / 2) / n) : 0;
}

// Which refresh is paced (27 Dec: against tearing in the Faces switcher): home-face frames,
// the Pals sheet's playing preview, and the sheet's moves (its slide up or down, the glide between faces, the pick's
// way home). Each kind keeps its own counts and its own learned us-a-row (a scaled preview draws slower than a face).
// A move wins over the preview: the preview is stopped while anything moves, and a move redraws more than its box.
enum { TE_K_NONE = -1, TE_K_FACE = 0, TE_K_PALS = 1, TE_K_PALS_MOVE = 2, TE_KINDS = 3 };
static inline int te_pace_kind(bool face, bool pals_preview, bool pals_moving)
{
    if (face) return TE_K_FACE;
    if (pals_moving) return TE_K_PALS_MOVE;
    if (pals_preview) return TE_K_PALS;
    return TE_K_NONE;
}
// Messages up (27 Dec evening): no hold at all, whatever the kind; it's for home's face frames, and Messages' own frames
// (a glide, a close) must never wait behind a face frame let through under it
static inline bool te_pace_skip_messages(bool messages_up) { return messages_up; }
// a finger on the glass or a page being dragged: never held, whatever the kind (a tap or a swipe is never delayed)
static inline bool te_pace_finger_skip(bool pressed, bool dragging) { return pressed || dragging; }
