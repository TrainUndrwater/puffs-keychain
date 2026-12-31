#include "ui_grow_logic.h"
#include <math.h>
#include <string.h>

#define GLASS 231   // of 233: the ring's own soft edge

int ui_grow_most(int x, int y, int w, int h, int r)
{
    if (w <= 0 || h <= 0) return UI_GROW_ONE;
    int k = UI_GROW_ONE + 16 * UI_GROW_ONE / w;
    if (k > UI_GROW_ONE * 105 / 100) k = UI_GROW_ONE * 105 / 100;
    float most = GLASS;                           // one that rests a little past it already: its corners 2 px more, no further
    const float mx = x + w / 2.0f - 233, my = y + h / 2.0f - 233;
    const float rest = hypotf(fabsf(mx) + w / 2.0f - r, fabsf(my) + h / 2.0f - r) + r + 2;
    if (rest > most) most = rest;
    for (; k > UI_GROW_ONE; k -= 8) {
        const float s = (float)k / UI_GROW_ONE;   // the far corner's round, from the middle of the glass
        const float ax = fabsf(mx) + (w / 2.0f - r) * s, ay = fabsf(my) + (h / 2.0f - r) * s;
        if (sqrtf(ax * ax + ay * ay) + r * s <= most) return k;
    }
    return UI_GROW_ONE;
}

#define SPREAD(c) (((c) | (uint32_t)(c) << 16) & 0x07E0F81F)
#define MIX(a, b, t) ((((a) * (32 - (t)) + (b) * (t)) >> 5) & 0x07E0F81F)   // t: 0..32
static uint16_t pick(const uint16_t *a, const uint16_t *b, int w, int32_t u, uint32_t ty)
{
    if (u < 0) u = 0;
    int i = u >> 16;
    if (i >= w) i = w - 1;
    const int j = i + 1 < w ? i + 1 : i;
    const uint32_t tx = (uint32_t)u >> 11 & 31;
    uint32_t t = MIX(SPREAD(a[i]), SPREAD(a[j]), tx);
    if (ty) { uint32_t v = MIX(SPREAD(b[i]), SPREAD(b[j]), tx); t = MIX(t, v, ty); }
    return (uint16_t)(t | t >> 16);
}
static float unit(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

void ui_grow_blit(uint16_t *dst, int stride, int bx, int by, int cx1, int cy1, int cx2, int cy2,
                  const uint16_t *src, int sst, int x, int y, int w, int h, int r, int k)
{
    const float s = (float)k / UI_GROW_ONE, W = w * s, H = h * s, R = r * s;
    const float left = x + (w - W) / 2, top = y + (h - H) / 2, right = left + W, foot = top + H;
    const int32_t step = (int32_t)(65536 / s);
    for (int v = cy1 > (int)floorf(top) ? cy1 : (int)floorf(top); v <= cy2 && v < foot; v++) {
        const float cy = v + 0.5f, rows = unit(v + 1 - top) * unit(foot - v);
        float dy = 0, in = 0;
        if (cy < top + R) dy = top + R - cy;
        else if (cy > foot - R) dy = cy - (foot - R);
        if (dy >= R + 0.5f) continue;
        if (dy > 0) in = R - sqrtf(dy < R ? R * R - dy * dy : 0);
        int a = (int)floorf(left + in) - 1, b = (int)ceilf(right - in);   // a pixel of soft edge more on each side
        // how much of the pixel is the cell: by its distance from the corner's round, or from the straight side
#define COVER(p) (dy > 0 && ((p) + 0.5f < left + R || (p) + 0.5f > right - R) ? unit(R + 0.5f - hypotf(dy, (p) + 0.5f < left + R ? left + R - ((p) + 0.5f) : (p) + 0.5f - (right - R))) : unit((p) + 1 - left) * unit(right - (p)) * rows)
        if (dy > 0) while (a - 1 > left && COVER(a - 1) > 0) a--;         // near the top the round is flat: its soft edge is long
        if (dy > 0) while (b + 1 < right && COVER(b + 1) > 0) b++;
        const float fv = (cy - top) / s - 0.5f;
        int32_t fy = (int32_t)(fv * 65536);
        if (fy < 0) fy = 0;
        int sy = fy >> 16;
        uint32_t ty = (uint32_t)fy >> 11 & 31;
        if (sy >= h - 1) { sy = h - 1; ty = 0; }
        const uint16_t *p = src + (size_t)sy * sst, *q = sy + 1 < h ? p + sst : p;
        const int32_t u0 = (int32_t)((0.5f - left) / s * 65536) - 32768;   // the source at pixel 0
        uint16_t *d = dst + (size_t)(v - by) * stride - bx;
        if (a < cx1) a = cx1;
        if (b > cx2) b = cx2;
        float c = 0;
        for (; a <= b && (c = COVER(a)) < 0.985f; a++) {
            const int t = (int)(c * 32 + 0.5f);
            if (t) { uint32_t m = MIX(SPREAD(d[a]), SPREAD(pick(p, q, w, u0 + a * step, ty)), t); d[a] = (uint16_t)(m | m >> 16); }
        }
        for (; b > a && (c = COVER(b)) < 0.985f; b--) {
            const int t = (int)(c * 32 + 0.5f);
            if (t) { uint32_t m = MIX(SPREAD(d[b]), SPREAD(pick(p, q, w, u0 + b * step, ty)), t); d[b] = (uint16_t)(m | m >> 16); }
        }
        if (k == UI_GROW_ONE && a <= b) { memcpy(d + a, p + (a - x), (size_t)(b - a + 1) * 2); continue; }
        for (int32_t u = u0 + a * step; a <= b; a++, u += step) d[a] = pick(p, q, w, u, ty);
    }
}
