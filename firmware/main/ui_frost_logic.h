// ui_frost_logic.h: the clear glass's sums, no LVGL (ui_frost.c draws; tests/host/test_ui_frost.py runs them).
//
// One shape: a w x h box holding a circle (w == h) or a bar with fully round ends (w > h). What's under it is
// kept at half size (every other row, pairs of pixels averaged) as LVGL draws it, strip by strip; the blur runs
// on that half-size copy (a quarter of the pixels) at most once a frame, and only when it changed; every strip
// then takes its glass from the blurred copy, stretched back (bilinear), with the rim drawn on top (27 Dec: the
// home buttons and the talking bar).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint16_t tint;      // RGB565
    uint8_t tint_a;     // over the blurred background, 0..255
    uint8_t blur;       // box radius at full size, two passes (run at half size: blur / 2)
    uint8_t rim_a;      // the 1.5 px white rim
    uint8_t rim_top_a;  // the rim along the top edge, brighter
} uf_look_t;

typedef struct {
    int w, h;           // the box, px
    int hw, hh;         // half size, rounded up
    uint16_t *cap;      // hw x hh RGB565: what's under it
    uint8_t *res;       // 3 planes of hw x hh (R, G, B, 8 bit): blurred and tinted
    uint8_t *line;      // a work row, max(hw, hh) * 3
    uint16_t *pic;      // optional, w x h RGB565: the glass stretched back to full size at each blur, so a strip's
                        // inside is a row copy (27 Dec, the home buttons over a playing face); NULL: stretched per strip
    int16_t *span;      // optional, 2 a row: with pic, the columns whose glass doesn't depend on what's under it
                        // (27 Dec, talkbar TE): baked into pic once per blur, so a strip copies them
    bool baked;         // pic holds the rim too (the whole shape, show_w == w); span says where
    int lo, hi;         // half rows captured since it was made (lo > hi: none)
    bool fresh;         // never blurred: rows not captured yet copy their nearest captured row
    bool stale;         // captured something new since the last blur
} uf_glass_t;

#define UF_HALF(n) (((n) + 1) / 2)
// what uf_init needs for a w x h box: 2 + 3 bytes a half-size pixel and the work row (rounded to 4)
#define UF_BYTES(w, h) ((5 * UF_HALF(w) * UF_HALF(h) + 3 * (UF_HALF(w) > UF_HALF(h) ? UF_HALF(w) : UF_HALF(h)) + 3) & ~3)
size_t uf_bytes(int w, int h);
void uf_init(uf_glass_t *g, int w, int h, uint8_t *mem);
#define UF_PIC_BYTES(w, h) ((size_t)(w) * (h) * 2)
void uf_set_pic(uf_glass_t *g, uint16_t *pic);   // after uf_init; filled at the next blur
// After uf_set_pic: 2 x h int16 (PSRAM). The first composite of the whole shape after a blur then bakes the rim
// into pic: every pixel whose coverage is whole comes out of a row copy, drawn exactly as before; only the outer
// anti-aliased ring (~280 px on the 364 x 84 bar, ~2,500 worked out per pixel until 27 Dec) mixes with what's under.
#define UF_SPAN_BYTES(h) ((size_t)(h) * 2 * sizeof(int16_t))
void uf_set_span(uf_glass_t *g, int16_t *span);
// The shape's middle, box columns x0..x1, every row: whole coverage (the glass hides what's under it there)
void uf_hole(int w, int h, int *x0, int *x1);
// Box rows y0..y1, columns x0..x1 as just drawn; px points at box pixel (x0, y0), rows stride pixels apart.
// Returns true when anything it keeps changed.
bool uf_capture(uf_glass_t *g, const uint16_t *px, int stride, int x0, int y0, int x1, int y1);
void uf_blur(uf_glass_t *g, const uf_look_t *k);     // cap -> res (blurred, tinted); stale off
// A blur only in a refresh that redraws the whole shape (27 Dec, photo on de8f9f7: a band-only refresh blurred, the
// band then a darker box in the lighter bar). false: keep the last blur and ask for the whole shape.
bool uf_may_blur(bool whole_refresh);
// pic (just set again) filled from the last blur, the glass already on screen; false: never blurred (nothing to fill)
bool uf_pic_refill(uf_glass_t *g);
// The glass over box rows y0..y1, columns x0..x1 (px as in uf_capture). g NULL or never blurred: a flat tint
// (no memory). The shape is the box's right-hand show_w px (a bar widening from its right end: show_w < w).
void uf_composite(uf_glass_t *g, uint16_t *px, int stride, int x0, int y0, int x1, int y1,
                  int w, int h, int show_w, const uf_look_t *k);
