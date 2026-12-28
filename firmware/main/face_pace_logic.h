// face_pace_logic.h: the home face's frame clock, its stored change boxes and its per-loop timing line
// (sprites.c). Pure arithmetic, no LVGL, no IDF: the host tests compile this file.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

// Frame k is due k * loop_ms / frames after the loop's start, from one clock (27 Dec: the period was
// loop_ms / frames in whole ms, 66 for 7600 / 114, so the loop took 7524 ms, not 7600)
static inline uint32_t face_due_ms(uint32_t k, uint32_t loop_ms, uint32_t frames)
{
    return frames ? (uint32_t)((uint64_t)k * loop_ms / frames) : 0;
}

// A frame's changed box (sprites_to_sd.py writes one per frame after the frames): ends exclusive,
// empty when x1 <= x0 or y1 <= y0. The same 8 bytes as in the file (u16 each, little-endian).
typedef struct { int16_t x0, y0, x1, y1; } face_box_t;

static inline bool face_box_empty(const face_box_t *b) { return b->x1 <= b->x0 || b->y1 <= b->y0; }

static inline void face_box_join(face_box_t *a, const face_box_t *b)
{
    if (face_box_empty(b)) return;
    if (face_box_empty(a)) { *a = *b; return; }
    if (b->x0 < a->x0) a->x0 = b->x0;
    if (b->y0 < a->y0) a->y0 = b->y0;
    if (b->x1 > a->x1) a->x1 = b->x1;
    if (b->y1 > a->y1) a->y1 = b->y1;
}

// every box inside the frame (a bad table is not used: the frames are compared as before)
static inline bool face_boxes_ok(const face_box_t *b, int n, int w, int h)
{
    for (int i = 0; i < n; i++) {
        if (b[i].x0 == 0 && b[i].y0 == 0 && b[i].x1 == 0 && b[i].y1 == 0) continue;
        if (b[i].x0 < 0 || b[i].y0 < 0 || b[i].x1 > w || b[i].y1 > h || b[i].x1 < b[i].x0 || b[i].y1 < b[i].y0) return false;
    }
    return true;
}

// The stored box is the change from the frame before, so it stands for what show_slot would compute only
// when the buffer on screen holds exactly that frame (fr: this buffer's frame, other: the one on screen;
// -1 = not a plain frame of this file: a still, a fade, an overlay, a clip, another file)
static inline bool face_box_usable(int n, int fr, int other)
{
    return n > 0 && fr >= 0 && fr < n && other == (fr ? fr - 1 : n - 1);
}

// Per-loop timings (27 Dec): count, sum and longest, microseconds
typedef struct { uint32_t n, sum_us, max_us; } face_tstat_t;

static inline void face_tstat_add(face_tstat_t *s, int64_t us)
{
    if (us < 0) us = 0;
    if (us > 100000000) us = 100000000;
    s->n++;
    s->sum_us += (uint32_t)us;
    if ((uint32_t)us > s->max_us) s->max_us = (uint32_t)us;
}

enum { FT_READ, FT_UNPACK, FT_BOX, FT_DRAW, FT_GLASS, FT_N };

// "pal: ms avg/max read 3.1/12 unpack 9.0/15 box 0.4/1 draw 11.2/18 glass 9.8/12; 2 late, gap 141"
// read: the card or the read-ahead's wait; unpack: the rows into the frame; box: what changed (stored or
// compared); draw: LVGL drawing a face refresh (waits for the glass left out); glass: its first strip sent
// to its last strip on the panel. late: frames shown 1.3x their period after the one before; gap: the longest.
static inline int face_timing_line(char *out, size_t size, const face_tstat_t t[FT_N], int late, int gap_ms)
{
    static const char *name[FT_N] = { "read", "unpack", "box", "draw", "glass" };
    int k = snprintf(out, size, "pal: ms avg/max");
    for (int i = 0; i < FT_N && k > 0 && (size_t)k < size; i++) {
        uint32_t avg10 = t[i].n ? (t[i].sum_us / t[i].n + 50) / 100 : 0;
        k += snprintf(out + k, size - k, " %s %u.%u/%u", name[i], (unsigned)(avg10 / 10), (unsigned)(avg10 % 10),
                      (unsigned)((t[i].max_us + 500) / 1000));
    }
    if (k > 0 && (size_t)k < size) k += snprintf(out + k, size - k, "; %d late, gap %d", late, gap_ms);
    return k;
}

// The Pals sheet's preview (27 Dec): the face's frame drawn scaled by k/256 about its top left (ox, oy on the glass,
// LVGL's pivot 0,0). A changed box b in the frame's pixels (ends exclusive) as glass rows and columns (ends
// inclusive, as lv_area_t), pad px wider each side for the scaled draw's filtering
static inline void face_box_scaled(const face_box_t *b, int ox, int oy, int k, int pad, int *x1, int *y1, int *x2, int *y2)
{
    *x1 = ox + (int)(((int64_t)b->x0 * k) >> 8) - pad;
    *y1 = oy + (int)(((int64_t)b->y0 * k) >> 8) - pad;
    *x2 = ox + (int)(((int64_t)b->x1 * k + 255) >> 8) + pad - 1;
    *y2 = oy + (int)(((int64_t)b->y1 * k + 255) >> 8) + pad - 1;
}
