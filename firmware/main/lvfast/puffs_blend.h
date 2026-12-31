// Faster colour fills for LVGL's software renderer (RGB565), through LVGL's own hook for
// custom blend routines (LV_DRAW_SW_ASM_CUSTOM). Same arithmetic as LVGL's C code, pixel for
// pixel (tests/host/test_blend_fast.py compares every colour and opacity), without a function
// call per pixel: on Music 22% of the drawing time was inside lv_color_16_16_mix, called once
// per pixel for every see-through card and slider (profile, perf/30fps, 13 Dec).
#ifndef PUFFS_BLEND_H
#define PUFFS_BLEND_H
#ifndef __ASSEMBLY__
#include <stdint.h>
#include <stddef.h>
#ifndef PUFFS_BLEND_HOST_TEST
#include "src/draw/sw/blend/lv_draw_sw_blend_private.h"
#include "src/misc/lv_color.h"
#endif

// lv_color_16_16_mix(c1, c2, mix) with c1 already spread (fg); mix is the 0..255 opacity
static inline __attribute__((always_inline)) uint16_t puffs_mix(uint32_t fg, uint16_t c1, uint16_t c2, uint8_t mix)
{
    if (mix == 255) return c1;
    if (mix == 0) return c2;
    uint32_t m = ((uint32_t)mix + 4) >> 3;
    uint32_t bg = (uint32_t)(c2 | ((uint32_t)c2 << 16)) & 0x7E0F81F;
    uint32_t r = ((((fg - bg) * m) >> 5) + bg) & 0x7E0F81F;
    return (uint16_t)((r >> 16) | r);
}
#define PUFFS_SPREAD(c) ((uint32_t)((c) | ((uint32_t)(c) << 16)) & 0x7E0F81F)

// One opacity along a row, two pixels at a time. What lies under a see-through card is mostly the same pair of colours again
// and again (a plain ground, or a soft one's dots): the last two pairs are remembered with what they became (30 Dec: the
// Speakers tiles' white was 16 of a frame's 46 ms). The same pixels as one by one. m: the opacity in 32nds
typedef struct { uint32_t in[2], out[2]; } puffs_pairs_t;
typedef uint32_t __attribute__((may_alias)) puffs_two_t;
static inline __attribute__((always_inline)) uint32_t puffs_mix32(uint32_t fg, uint32_t p, uint32_t m)
{
    const uint32_t bg = (p | (p << 16)) & 0x7E0F81F, r = ((((fg - bg) * m) >> 5) + bg) & 0x7E0F81F;
    return ((r >> 16) | r) & 0xFFFF;
}
static inline __attribute__((always_inline)) uint32_t puffs_mix_two(uint32_t fg, uint32_t p, uint32_t m)
{
    const uint32_t a = p & 0xFFFF, b = p >> 16, x = puffs_mix32(fg, a, m);
    return x | (a == b ? x : puffs_mix32(fg, b, m)) << 16;
}
static inline void puffs_pairs_init(puffs_pairs_t *k, uint32_t fg, uint32_t m)
{
    k->in[0] = 0;
    k->in[1] = 0xFFFFFFFFu;
    k->out[0] = puffs_mix_two(fg, 0, m);
    k->out[1] = puffs_mix_two(fg, 0xFFFFFFFFu, m);
}
static inline void puffs_opa_run(uint16_t *d, int32_t w, uint32_t fg, uint32_t m, puffs_pairs_t *k)
{
    if (w > 0 && ((uintptr_t)d & 2)) { *d = (uint16_t)puffs_mix32(fg, *d, m); d++; w--; }
    puffs_two_t *q = (puffs_two_t *)(void *)d;
    uint32_t i0 = k->in[0], o0 = k->out[0], i1 = k->in[1], o1 = k->out[1];
    for (; w >= 2; w -= 2, q++) {
        const uint32_t p = *q;
        if (p == i0) *q = o0;
        else if (p == i1) *q = o1;
        else {   // the older one goes
            i1 = i0; o1 = o0;
            i0 = p; o0 = puffs_mix_two(fg, p, m);
            *q = o0;
        }
    }
    k->in[0] = i0; k->out[0] = o0; k->in[1] = i1; k->out[1] = o1;
    if (w) { d = (uint16_t *)(void *)q; *d = (uint16_t)puffs_mix32(fg, *d, m); }
}

// one opacity for the whole area, no mask
static inline void puffs_fill_opa(uint16_t *d, int32_t w, int32_t h, int32_t stride, uint16_t c, uint8_t opa)
{
    const uint32_t fg = PUFFS_SPREAD(c), m = ((uint32_t)opa + 4) >> 3;
    if (opa == 255) {   // (LVGL never comes here with 255; kept equal to the mix all the same)
        for (int32_t y = 0; y < h; y++, d = (uint16_t *)((uint8_t *)d + stride)) for (int32_t x = 0; x < w; x++) d[x] = c;
        return;
    }
    if (opa == 0) return;
    puffs_pairs_t k;
    puffs_pairs_init(&k, fg, m);
    for (int32_t y = 0; y < h; y++, d = (uint16_t *)((uint8_t *)d + stride)) puffs_opa_run(d, w, fg, m, &k);
}

// a mask (letters, rounded corners), full opacity
static inline void puffs_fill_mask(uint16_t *d, int32_t w, int32_t h, int32_t stride, uint16_t c,
                                   const uint8_t *mask, int32_t mask_stride)
{
    const uint32_t fg = PUFFS_SPREAD(c);
    puffs_pairs_t k2 = { { 0 }, { 0 } };
    uint32_t same = 0;                 // the opacity k2 is for (never 0 or 255)
    for (int32_t y = 0; y < h; y++) {
        int32_t x = 0;
        for (; x < w && ((uintptr_t)(mask + x) & 3); x++) {
            uint8_t a = mask[x];
            if (a) d[x] = puffs_mix(fg, c, d[x], a);
        }
        for (; x <= w - 4; x += 4) {   // most of a mask is all-clear or all-solid
            uint32_t a4 = *(const uint32_t *)(const void *)(mask + x);
            if (a4 == 0) continue;
            if (a4 == 0xFFFFFFFFu) { d[x] = c; d[x + 1] = c; d[x + 2] = c; d[x + 3] = c; continue; }
            if (a4 == (a4 & 0xFF) * 0x01010101u) {   // a see-through card's rounded rows: its own opacity from corner to corner
                int32_t e = x + 4;
                while (e <= w - 4 && *(const uint32_t *)(const void *)(mask + e) == a4) e += 4;
                if (e - x >= 16) {
                    const uint32_t m = ((a4 & 0xFF) + 4) >> 3;
                    if (same != (a4 & 0xFF)) { same = a4 & 0xFF; puffs_pairs_init(&k2, fg, m); }
                    puffs_opa_run(d + x, e - x, fg, m, &k2);
                    x = e - 4;
                    continue;
                }
            }
            for (int32_t k = 0; k < 4; k++) {
                uint8_t a = mask[x + k];
                if (a) d[x + k] = puffs_mix(fg, c, d[x + k], a);
            }
        }
        for (; x < w; x++) {
            uint8_t a = mask[x];
            if (a) d[x] = puffs_mix(fg, c, d[x], a);
        }
        d = (uint16_t *)((uint8_t *)d + stride);
        mask += mask_stride;
    }
}

// a mask and an overall opacity: LV_OPA_MIX2(mask, opa) per pixel
static inline void puffs_fill_mask_opa(uint16_t *d, int32_t w, int32_t h, int32_t stride, uint16_t c,
                                       const uint8_t *mask, int32_t mask_stride, uint8_t opa)
{
    const uint32_t fg = PUFFS_SPREAD(c);
    if (opa == 0) return;   // every pixel's mix would be 0: nothing changes
    for (int32_t y = 0; y < h; y++) {
        int32_t x = 0;
        for (; x < w && ((uintptr_t)(mask + x) & 3); x++) {
            uint8_t a = (uint8_t)(((int32_t)mask[x] * opa) >> 8);
            if (a) d[x] = puffs_mix(fg, c, d[x], a);
        }
        for (; x <= w - 4; x += 4) {
            if (*(const uint32_t *)(const void *)(mask + x) == 0) continue;   // clear mask: untouched
            for (int32_t k = 0; k < 4; k++) {
                uint8_t a = (uint8_t)(((int32_t)mask[x + k] * opa) >> 8);
                if (a) d[x + k] = puffs_mix(fg, c, d[x + k], a);
            }
        }
        for (; x < w; x++) {
            uint8_t a = (uint8_t)(((int32_t)mask[x] * opa) >> 8);
            if (a) d[x] = puffs_mix(fg, c, d[x], a);
        }
        d = (uint16_t *)((uint8_t *)d + stride);
        mask += mask_stride;
    }
}

// a picture with an alpha plane (RGB565A8: the row pictures of ui_cache.c), full opacity:
// solid runs are copied, clear runs skipped, the rest mixed as lv_color_16_16_mix(src, dest, a)
static inline void puffs_image_mask(uint16_t *d, int32_t w, int32_t h, int32_t stride, const uint16_t *src, int32_t src_stride,
                                    const uint8_t *mask, int32_t mask_stride)
{
    for (int32_t y = 0; y < h; y++) {
        int32_t x = 0;
        for (; x < w && ((uintptr_t)(mask + x) & 3); x++) {
            uint8_t a = mask[x];
            if (a) d[x] = puffs_mix(PUFFS_SPREAD(src[x]), src[x], d[x], a);
        }
        for (; x <= w - 4; x += 4) {
            uint32_t a4 = *(const uint32_t *)(const void *)(mask + x);
            if (a4 == 0) continue;
            if (a4 == 0xFFFFFFFFu) { d[x] = src[x]; d[x + 1] = src[x + 1]; d[x + 2] = src[x + 2]; d[x + 3] = src[x + 3]; continue; }
            for (int32_t k = 0; k < 4; k++) {
                uint8_t a = mask[x + k];
                if (a) d[x + k] = puffs_mix(PUFFS_SPREAD(src[x + k]), src[x + k], d[x + k], a);
            }
        }
        for (; x < w; x++) {
            uint8_t a = mask[x];
            if (a) d[x] = puffs_mix(PUFFS_SPREAD(src[x]), src[x], d[x], a);
        }
        d = (uint16_t *)((uint8_t *)d + stride);
        src = (const uint16_t *)((const uint8_t *)src + src_stride);
        mask += mask_stride;
    }
}

#ifndef PUFFS_BLEND_HOST_TEST
static inline uint16_t puffs_c16(lv_color_t c) { return (uint16_t)(((c.red & 0xF8) << 8) + ((c.green & 0xFC) << 3) + ((c.blue & 0xF8) >> 3)); }
static inline lv_result_t puffs_blend_opa(lv_draw_sw_blend_fill_dsc_t *dsc)
{
    puffs_fill_opa(dsc->dest_buf, dsc->dest_w, dsc->dest_h, dsc->dest_stride, puffs_c16(dsc->color), dsc->opa);
    return LV_RESULT_OK;
}
static inline lv_result_t puffs_blend_mask(lv_draw_sw_blend_fill_dsc_t *dsc)
{
    puffs_fill_mask(dsc->dest_buf, dsc->dest_w, dsc->dest_h, dsc->dest_stride, puffs_c16(dsc->color), dsc->mask_buf, dsc->mask_stride);
    return LV_RESULT_OK;
}
static inline lv_result_t puffs_blend_mask_opa(lv_draw_sw_blend_fill_dsc_t *dsc)
{
    puffs_fill_mask_opa(dsc->dest_buf, dsc->dest_w, dsc->dest_h, dsc->dest_stride, puffs_c16(dsc->color), dsc->mask_buf,
                        dsc->mask_stride, dsc->opa);
    return LV_RESULT_OK;
}
static inline lv_result_t puffs_blend_image_mask(lv_draw_sw_blend_image_dsc_t *dsc)
{
    puffs_image_mask(dsc->dest_buf, dsc->dest_w, dsc->dest_h, dsc->dest_stride, dsc->src_buf, dsc->src_stride, dsc->mask_buf,
                     dsc->mask_stride);
    return LV_RESULT_OK;
}
#define LV_DRAW_SW_RGB565_BLEND_NORMAL_TO_RGB565_WITH_MASK(dsc)  puffs_blend_image_mask(dsc)
#define LV_DRAW_SW_COLOR_BLEND_TO_RGB565_WITH_OPA(dsc)      puffs_blend_opa(dsc)
#define LV_DRAW_SW_COLOR_BLEND_TO_RGB565_WITH_MASK(dsc)     puffs_blend_mask(dsc)
#define LV_DRAW_SW_COLOR_BLEND_TO_RGB565_MIX_MASK_OPA(dsc)  puffs_blend_mask_opa(dsc)
#endif
#endif
#endif
