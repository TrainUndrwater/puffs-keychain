// pal_fast_logic.h: the Pals sheet's pictures drawn scaled while the sheet moves (27 Dec, device: glide 17-24 fps at
// 136-143 us/row, slide up 24-29 fps at 89-98 us/row). Only two sizes of each face are kept (150 and 270 px), so a
// slot between them (190, 230) and a face whose picture isn't made yet (its 80 px small one) were drawn by LVGL's
// image transform every frame: bilinear, through a scratch buffer, ~3x a plain copy. While anything moves they are
// drawn here instead: nearest-neighbour rows straight into the strip, one read per pixel, no new memory. At rest LVGL
// draws them as before (the look at rest is unchanged). Pure arithmetic, no LVGL: the host test compiles this file.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct { int32_t x1, y1, x2, y2; } pal_rect_t;   // inclusive, as lv_area_t

// LVGL's own draw only when it must: moving, a plain RGB565 picture, fully opaque, scaled (not 1:1), not turned
static inline bool pal_fast_wanted(bool moving, bool rgb565, int opa, int scale, int rotation)
{
    return moving && rgb565 && opa >= 255 && scale != 256 && scale > 0 && rotation == 0;
}

// where a w x h picture at (x1, y1), scaled about its pivot (px, py, from its top left), lands on the screen
static inline pal_rect_t pal_fast_rect(int32_t x1, int32_t y1, int32_t w, int32_t h, int32_t px, int32_t py, int scale)
{
    pal_rect_t r;
    r.x1 = x1 + px - (px * scale) / 256;
    r.y1 = y1 + py - (py * scale) / 256;
    int32_t dw = (w * scale + 128) / 256, dh = (h * scale + 128) / 256;
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    r.x2 = r.x1 + dw - 1;
    r.y2 = r.y1 + dh - 1;
    return r;
}

// Draws the RGB565 picture src (sw x sh, src_stride pixels a row) stretched over `r` into dst (a strip: its top left
// pixel is screen (bx, by), dst_stride pixels a row), only where `clip` allows. Nearest pixel, 16.16 steps; the
// centre of each screen pixel picks its source pixel, so 1:1 is an exact copy. Returns the rows drawn.
static inline int pal_fast_blit(uint16_t *dst, int32_t dst_stride, int32_t bx, int32_t by, pal_rect_t clip,
                                const uint16_t *src, int32_t sw, int32_t sh, int32_t src_stride, pal_rect_t r)
{
    int32_t x1 = clip.x1 > r.x1 ? clip.x1 : r.x1, x2 = clip.x2 < r.x2 ? clip.x2 : r.x2;
    int32_t y1 = clip.y1 > r.y1 ? clip.y1 : r.y1, y2 = clip.y2 < r.y2 ? clip.y2 : r.y2;
    if (x1 > x2 || y1 > y2 || sw <= 0 || sh <= 0) return 0;
    int32_t rw = r.x2 - r.x1 + 1, rh = r.y2 - r.y1 + 1;
    uint32_t sx_step = (uint32_t)(((int64_t)sw << 16) / rw), sy_step = (uint32_t)(((int64_t)sh << 16) / rh);
    uint32_t fx0 = (uint32_t)(x1 - r.x1) * sx_step + sx_step / 2;
    int rows = 0;
    for (int32_t y = y1; y <= y2; y++, rows++) {
        uint32_t sy = ((uint32_t)(y - r.y1) * sy_step + sy_step / 2) >> 16;
        if (sy >= (uint32_t)sh) sy = (uint32_t)sh - 1;
        const uint16_t *s = src + (int64_t)sy * src_stride;
        uint16_t *d = dst + (int64_t)(y - by) * dst_stride + (x1 - bx);
        uint32_t fx = fx0;
        for (int32_t x = x1; x <= x2; x++, fx += sx_step) {
            uint32_t sx = fx >> 16;
            *d++ = s[sx < (uint32_t)sw ? sx : (uint32_t)sw - 1];
        }
    }
    return rows;
}
