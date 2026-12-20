// ui_glass_logic.c: see ui_glass_logic.h. Everything is worked out in floats, premultiplied, once.
#include "ui_glass_logic.h"
#include <math.h>
#include <stddef.h>

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// signed distance to the rounded rect (w x h, corner r) whose top left is (0, 0): < 0 inside
static float sdf(float x, float y, int w, int h, int r)
{
    float hx = w / 2.0f, hy = h / 2.0f;
    float qx = fabsf(x - hx) - (hx - r), qy = fabsf(y - hy) - (hy - r);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    float in = qx > qy ? qx : qy;
    return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - r;
}

// "over" in premultiplied light: (c, a) gets (src colour s, opacity t) on top
static void over(float c[3], float *a, const float s[3], float t)
{
    for (int k = 0; k < 3; k++) c[k] = s[k] * t + c[k] * (1 - t);
    *a = t + *a * (1 - t);
}

static uint16_t to565(const float c[3], float a)   // c premultiplied
{
    float r = a > 0 ? c[0] / a : 0, g = a > 0 ? c[1] / a : 0, b = a > 0 ? c[2] / a : 0;
    int R = (int)(clampf(r, 0, 1) * 31 + 0.5f), G = (int)(clampf(g, 0, 1) * 63 + 0.5f), B = (int)(clampf(b, 0, 1) * 31 + 0.5f);
    return (uint16_t)((R << 11) | (G << 5) | B);
}

void gl_render(uint16_t *rgb, uint8_t *a, int w, int h, int r, const gl_look_t *L)
{
    const int pw = w + 2 * GL_PAD, ph = h + 2 * GL_PAD;
    const float fill[3] = { ((L->fill >> 16) & 255) / 255.0f, ((L->fill >> 8) & 255) / 255.0f, (L->fill & 255) / 255.0f };
    const float white[3] = { 1, 1, 1 }, black[3] = { 0, 0, 0 };
    for (int py = 0; py < ph; py++)
        for (int px = 0; px < pw; px++) {
            float x = px + 0.5f - GL_PAD, y = py + 0.5f - GL_PAD;
            float d = sdf(x, y, w, h, r);
            float c[3] = { 0, 0, 0 }, al = 0;
            // the drop shadow, 2 px lower, fading over 4 px outside the shape
            float ds = sdf(x, y - 2, w, h, r);
            if (ds < 4) over(c, &al, black, L->drop_a / 255.0f * clampf(1 - ds / 4, 0, 1) * clampf(ds + 0.5f, 0, 1));
            float cov = clampf(0.5f - d, 0, 1);   // anti-aliased edge
            if (cov > 0) {
                float f;   // 0 at the top .. 1 at the bottom
                if (L->radial) {
                    float dx = (x - w / 2.0f) / (w / 2.0f), dy = y / (float)h;
                    f = clampf(sqrtf(dx * dx * 0.5f + dy * dy), 0, 1);
                } else {
                    f = clampf(y / h, 0, 1);
                }
                float t = (L->a_top + (L->a_bot - L->a_top) * f) / 255.0f;
                // the inner light: the edge's slope (up = -1, down = +1) from the distance field
                float ny = sdf(x, y + 0.5f, w, h, r) - sdf(x, y - 0.5f, w, h, r);
                float depth = -d;   // px inside the edge
                float hi = ny < 0 ? -ny * clampf(1 - (depth - 1) / 2.5f, 0, 1) : 0;   // top: bright, 1-3 px in
                float sh = ny > 0 ? ny * clampf(1 - (depth - 1) / 5.0f, 0, 1) : 0;     // bottom: soft, 1-6 px in
                float cc[3] = { 0, 0, 0 }, ca = 0;
                over(cc, &ca, fill, t);
                if (sh > 0) over(cc, &ca, black, L->shade_a / 255.0f * sh);
                if (hi > 0) over(cc, &ca, white, L->hi_a / 255.0f * hi);
                if (depth < 1.0f) over(cc, &ca, white, L->rim_a / 255.0f);   // the 1 px rim
                // the shape (cc, ca) over the shadow, by its coverage
                for (int k = 0; k < 3; k++) c[k] = cc[k] * cov + c[k] * (1 - ca * cov);
                al = ca * cov + al * (1 - ca * cov);
            }
            int i = py * pw + px;
            rgb[i] = to565(c, al);
            a[i] = (uint8_t)(clampf(al, 0, 1) * 255 + 0.5f);
        }
}

static void put(uint16_t *rgb, uint8_t *a, int i, int R, int G, int B, int t)   // 8-bit colour, t 0..255 over (i)
{
    if (t <= 0) return;
    int da = a[i], na = t + da * (255 - t) / 255;
    if (na <= 0) return;
    uint16_t p = rgb[i];
    int dr = ((p >> 11) & 31) * 255 / 31, dg = ((p >> 5) & 63) * 255 / 63, db = (p & 31) * 255 / 31;
    int k = da * (255 - t) / 255;   // what's left of the picture under it
    int r = (R * t + dr * k) / na, g = (G * t + dg * k) / na, b = (B * t + db * k) / na;
    rgb[i] = (uint16_t)(((r * 31 / 255) << 11) | ((g * 63 / 255) << 5) | (b * 31 / 255));
    a[i] = (uint8_t)na;
}

void gl_put_mask(uint16_t *rgb, uint8_t *a, int pw, int ph, const uint8_t *m, int g_w, int g_h, int x, int y, uint32_t col)
{
    for (int gy = 0; gy < g_h; gy++)
        for (int gx = 0; gx < g_w; gx++) {
            int X = x + gx, Y = y + gy;
            if (X < 0 || Y < 0 || X >= pw || Y >= ph) continue;
            put(rgb, a, Y * pw + X, (col >> 16) & 255, (col >> 8) & 255, col & 255, m[gy * g_w + gx]);
        }
}

void gl_put_argb(uint16_t *rgb, uint8_t *a, int pw, int ph, const uint8_t *argb, int stride, int g_w, int g_h, int x, int y)
{
    for (int gy = 0; gy < g_h; gy++)
        for (int gx = 0; gx < g_w; gx++) {
            int X = x + gx, Y = y + gy;
            if (X < 0 || Y < 0 || X >= pw || Y >= ph) continue;
            const uint8_t *s = argb + (size_t)gy * stride + gx * 4;   // B, G, R, A in memory
            put(rgb, a, Y * pw + X, s[2], s[1], s[0], s[3]);
        }
}
