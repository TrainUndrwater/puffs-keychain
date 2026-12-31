#pragma once
// One row of the gradient backdrop, worked out straight into dst: the one arithmetic behind the kept tiles
// (music_band_tile) and behind a fade, where ui_backdrop.c works the rows out in the strip itself (31 Dec: a fade that
// wrote its tiles again in PSRAM for each step had to be split over frames). Inline: music_logic.c is built small.
#include <stdbool.h>
#include <stdint.h>

// 0..15 sixteenths of one step of 5 bits (8) / 6 bits (4), as >> truncates
static const uint8_t UI_BAYER4[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

static inline int ui_blend_ch(uint32_t c, int s) { return (int)((c >> s) & 255); }

// 0..1024: how much of the bottom colour row y of h has, rising from start_y (smoothstep)
static inline int ui_blend_rise(int y, int h, int start_y)
{
    if (y <= start_y) return 0;
    int t = (y - start_y) * 1024 / (h - 1 - start_y > 0 ? h - 1 - start_y : 1);
    if (t > 1024) t = 1024;
    return (int)((int64_t)t * t * (3 * 1024 - 2 * t) / (1024LL * 1024));
}

// n pixels from x0 of a row w wide: left to right, f/1024 of it the bottom colour, dithered with row dither_y
static inline void ui_blend_row(uint32_t left, uint32_t right, uint32_t bot, uint16_t *dst, int w, int x0, int n, int f, int dither_y)
{
    // along a row each colour is a straight line in t (0..256 across): it starts at a and climbs by c a step of t
    int a[3], c[3], most = 0;
    const int span = w > 1 ? w - 1 : 1;
    int t = w > 1 ? x0 * 256 / span : 0, e = w > 1 ? x0 * 256 % span : 0;   // t = x * 256 / (w - 1), stepped: no division
    for (int k = 0; k < 3; k++) {
        const int sh = 16 - 8 * k, l = ui_blend_ch(left, sh), r = ui_blend_ch(right, sh), b = ui_blend_ch(bot, sh);
        c[k] = (r - l) * (1024 - f);
        a[k] = l * 256 * (1024 - f) + b * 256 * f + c[k] * t;
        if (l > most) most = l;
        if (r > most) most = r;
        if (b > most) most = b;
    }
    const uint8_t *by = UI_BAYER4[dither_y & 3];
    int ar = a[0], ag = a[1], ab = a[2];
    const int cr = c[0], cg = c[1], cb = c[2], step = w > 1 ? 256 : 0;
    const int top = most * 16 + 15 * 8 > 4095;   // only near white can the dither run over
    for (int i = 0; i < n; i++) {
        const int d = by[(x0 + i) & 3];
        int rr = (ar >> 14) + d * 8, gg = (ag >> 14) + d * 4, bb = (ab >> 14) + d * 8;   // x 16 (never below 0)
        if (top) {
            if (rr > 4095) rr = 4095;
            if (gg > 4095) gg = 4095;
            if (bb > 4095) bb = 4095;
        }
        dst[i] = (uint16_t)(((rr >> 7) << 11) | ((gg >> 6) << 5) | (bb >> 7));
        for (e += step; e >= span; e -= span) { ar += cr; ag += cg; ab += cb; }
    }
}

// Four rows at once, one under the other (dither rows dither_y .. +3), all with the same f: what a fade draws (31 Dec: a row
// at a time was some 46 cycles a pixel, 15 of a frame's 45 ms; so it's about 14). The three colours are worked out once for
// two columns, in one word, each with the dither's four bits under it, so that a pixel is one addition and one mask: blue in
// bits 0-8, red 11-19, green 21-30; >> 4 they stand as 0x07E0F81F, the spread form of 565. ui_blend_row's pixels but for that
// every second column takes its neighbour's colour (half a step of t).
// false: an odd width, or a colour so light that the dither could run over (nothing drawn: ui_blend_row does it)
static inline bool ui_blend_rows4(uint32_t left, uint32_t right, uint32_t bot, uint16_t *dst, uint32_t stride, int w, int x0, int n, int f, int dither_y)
{
    int32_t a[3], c[3];
    const int span = w > 1 ? w - 1 : 1, step = w > 1 ? 512 : 0;   // t of two columns
    const int t = w > 1 ? x0 * 256 / span : 0;
    int e = w > 1 ? x0 * 256 % span : 0;
    if (n & 1) return false;   // (Puffs draws even widths only)
    for (int k = 0; k < 3; k++) {
        const int sh = 16 - 8 * k, l = ui_blend_ch(left, sh), r = ui_blend_ch(right, sh), b = ui_blend_ch(bot, sh);
        if (l * 16 + 15 * 8 > 4095 || r * 16 + 15 * 8 > 4095 || b * 16 + 15 * 8 > 4095) return false;
        c[k] = (r - l) * (1024 - f);
        a[k] = l * 256 * (1024 - f) + b * 256 * f + c[k] * t;
    }
    uint32_t by[16];   // a column's four, then the next one's
    for (int k = 0; k < 16; k++) by[k] = UI_BAYER4[(dither_y + k) & 3][(x0 + k / 4) & 3] * ((1u << 0) | (1u << 11) | (1u << 21));
    int32_t ar = a[0], ag = a[1], ab = a[2];
    const int32_t cr = c[0], cg = c[1], cb = c[2];
#define UI_BLEND_PUT(d, by) do { const uint32_t p = ((v + (by)) >> 4) & 0x07E0F81F; *(uint16_t *)(void *)(d) = (uint16_t)(p | p >> 16); } while (0)
// (row after row: gcc would work on all four at once and run out of registers)
#define UI_BLEND_NEXT(d) do { (d) += stride; __asm__ volatile("" : "+r"(d) : : "memory"); } while (0)
    int q = 0;
    uint8_t *at = (uint8_t *)dst;
    for (const uint8_t *const end = at + n * 2; at < end; at += 4, q ^= 8) {
        const uint32_t v = (uint32_t)(ar >> 17) << 11 | (uint32_t)(ag >> 16) << 21 | (uint32_t)(ab >> 17);
        const uint32_t *o = by + q;
        uint8_t *d = at;
        UI_BLEND_PUT(d, o[0]); UI_BLEND_PUT(d + 2, o[4]); UI_BLEND_NEXT(d);
        UI_BLEND_PUT(d, o[1]); UI_BLEND_PUT(d + 2, o[5]); UI_BLEND_NEXT(d);
        UI_BLEND_PUT(d, o[2]); UI_BLEND_PUT(d + 2, o[6]); UI_BLEND_NEXT(d);
        UI_BLEND_PUT(d, o[3]); UI_BLEND_PUT(d + 2, o[7]);
        for (e += step; e >= span; e -= span) { ar += cr; ag += cg; ab += cb; }
    }
#undef UI_BLEND_PUT
#undef UI_BLEND_NEXT
    return true;
}
