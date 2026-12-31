// The row pictures of ui_cache.c, as runs (no LVGL here: tests/host/test_ui_cache.py).
//
// A bubble or a card's text is mostly one flat colour or nothing, so a picture line is kept
// as runs, not pixels: a flat run is filled without reading any memory (pictures live in
// PSRAM, which is slow to read), only letters and edges are stored pixel by pixel. A line is
// a row of 16-bit words: (kind << 14 | count), then the run's data, ending with a 0 word.
//   SKIP  nothing drawn                      (no data)
//   FILL  one colour, one alpha              (2 words: colour, alpha)
//   COPY  solid pixels                       (count words)
//   MIX   pixels with their own alpha        (count words, then count bytes padded to a word)
// Drawing mixes exactly as LVGL does: lv_color_16_16_mix(colour, what is there, alpha).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "puffs_blend.h"

enum { UC_SKIP = 0, UC_FILL = 1, UC_COPY = 2, UC_MIX = 3 };
#define UC_FLAT_MIN   6      // a flat run shorter than this stays with its neighbours
#define UC_SOLID_MIN  8      // so does a solid stretch shorter than this
#define UC_LINE_WORDS(w) (2 * (size_t)(w) + 8)   // the most a line of w pixels can take

static inline int uc_flat(const uint16_t *col, const uint8_t *al, int x, int w)
{
    int n = 1;
    while (x + n < w && al[x + n] == al[x] && col[x + n] == col[x]) n++;
    return n;
}

// one line (colours, alphas; a colour under alpha 0 is ignored) -> words written to out
static inline size_t uc_encode_line(const uint16_t *col, const uint8_t *al, int w, uint16_t *out)
{
    uint16_t *o = out;
    int x = 0;
    while (x < w) {
        if (al[x] == 0) {
            int n = 1;
            while (x + n < w && al[x + n] == 0) n++;
            if (x + n >= w) break;   // nothing more on this line
            *o++ = (uint16_t)(UC_SKIP << 14 | n);
            x += n;
            continue;
        }
        int n = uc_flat(col, al, x, w);
        if (n >= UC_FLAT_MIN) {
            *o++ = (uint16_t)(UC_FILL << 14 | n);
            *o++ = col[x];
            *o++ = al[x];
            x += n;
            continue;
        }
        // pixel by pixel, up to the next gap or the next long flat run
        int j = x + n;
        while (j < w && al[j] != 0) {
            int k = uc_flat(col, al, j, w);
            if (k >= UC_FLAT_MIN) break;
            j += k;
        }
        while (x < j) {
            int s = x;   // a long solid stretch is copied; the rest is mixed
            while (s < j) {
                int e = s;
                while (e < j && al[e] == 255) e++;
                if (e - s >= UC_SOLID_MIN) break;
                s = e < j ? e + 1 : j;
            }
            if (s > x) {
                int m = s - x;
                *o++ = (uint16_t)(UC_MIX << 14 | m);
                memcpy(o, col + x, (size_t)m * 2);
                o += m;
                memcpy(o, al + x, (size_t)m);
                if (m & 1) ((uint8_t *)o)[m] = 0;
                o += (m + 1) / 2;
                x = s;
            }
            if (x < j) {
                int e = x;
                while (e < j && al[e] == 255) e++;
                int m = e - x;
                *o++ = (uint16_t)(UC_COPY << 14 | m);
                memcpy(o, col + x, (size_t)m * 2);
                o += m;
                x = e;
            }
        }
    }
    *o++ = 0;
    return (size_t)(o - out);
}

// Draw a line's pixels a..b (picture x, inclusive) onto d, where d[0] is the pixel at a
static inline void uc_draw_line(const uint16_t *op, uint16_t *d, int a, int b)
{
    int x = 0;
    while (x <= b) {
        uint16_t word = *op++;
        int n = word & 0x3FFF, kind = word >> 14;
        if (kind == UC_SKIP) {
            if (n == 0) return;
            x += n;
            continue;
        }
        int from = x < a ? a : x, to = x + n - 1 > b ? b : x + n - 1;
        if (kind == UC_FILL) {
            uint16_t c = op[0];
            uint8_t al = (uint8_t)op[1];
            op += 2;
            if (al == 255) for (int i = from; i <= to; i++) d[i - a] = c;
            else {
                const uint32_t fg = PUFFS_SPREAD(c);
                for (int i = from; i <= to; i++) d[i - a] = puffs_mix(fg, c, d[i - a], al);
            }
        } else if (kind == UC_COPY) {
            if (to >= from) memcpy(d + (from - a), op + (from - x), (size_t)(to - from + 1) * 2);
            op += n;
        } else {
            const uint8_t *al = (const uint8_t *)(op + n);
            for (int i = from; i <= to; i++) {
                uint16_t c = op[i - x];
                d[i - a] = puffs_mix(PUFFS_SPREAD(c), c, d[i - a], al[i - x]);
            }
            op += n + (n + 1) / 2;
        }
        x += n;
    }
}

// A line back to colours and alphas (w pixels each)
static inline void uc_decode_line(const uint16_t *op, uint16_t *col, uint8_t *al, int w)
{
    int x = 0;
    memset(col, 0, (size_t)w * 2);
    memset(al, 0, (size_t)w);
    for (;;) {
        uint16_t word = *op++;
        int n = word & 0x3FFF, kind = word >> 14;
        if (kind == UC_SKIP) {
            if (n == 0) return;
        } else if (kind == UC_FILL) {
            for (int i = 0; i < n; i++) { col[x + i] = op[0]; al[x + i] = (uint8_t)op[1]; }
            op += 2;
        } else if (kind == UC_COPY) {
            memcpy(col + x, op, (size_t)n * 2);
            memset(al + x, 255, (size_t)n);
            op += n;
        } else {
            memcpy(col + x, op, (size_t)n * 2);
            memcpy(al + x, op + n, (size_t)n);
            op += n + (n + 1) / 2;
        }
        x += n;
    }
}

// The pictures are a convenience and must never compete with a voice ask or a short heap
// (owner, 13 Dec, beta build in real use: black chat backdrop, slow replies, a restart). While
// this says true every picture is given back and none is made; rows draw themselves.
#define UC_YIELD_PS  (400 * 1024)   // free PSRAM under this (29 Dec: never less left in a talk)
#define UC_YIELD_INT (24 * 1024)    // free internal RAM under this
// The same line, give or take UC_STEP of a pixel's 32 or 64 levels: two soft edges on top of each other (a tail under its bubble's
// corner) round once as a picture and twice as LVGL draws them, which nobody can see
#define UC_STEP 1
static inline bool uc_same_line(const uint16_t *a, const uint16_t *b, int w)
{
    for (int x = 0; x < w; x++) {
        if (a[x] == b[x]) continue;
        const int r = (a[x] >> 11) - (b[x] >> 11), g = (a[x] >> 5 & 63) - (b[x] >> 5 & 63), l = (a[x] & 31) - (b[x] & 31);
        if (r > UC_STEP || r < -UC_STEP || g > 2 * UC_STEP || g < -2 * UC_STEP || l > UC_STEP || l < -UC_STEP) return false;
    }
    return true;
}

// A talk's first seconds take its big pieces: nothing of ours is held then. After that it scrolls with pictures too (29 Dec: Messages
// ran at 19-20 fps in a call, nearly all of it drawing text and bubbles again), made only while there's far more room than that
#define UC_TALK_MS 3000
#define UC_FLOOR_TALK (600 * 1024)
#define UC_BUDGET_TALK (300 * 1024)
#define UC_STILL_MS 300              // a list that moved less long ago gets no new picture: making one holds the screen up
static inline bool uc_talk_begins(bool talk, int64_t now, int64_t *since)
{
    if (!talk) *since = 0;
    else if (!*since) *since = now;
    return talk && now - *since < UC_TALK_MS;
}
static inline bool uc_must_yield(bool talk_begins, size_t ps_free, size_t int_free)
{
    return talk_begins || ps_free < UC_YIELD_PS || int_free < UC_YIELD_INT;
}
