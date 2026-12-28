#include "pals_logic.h"

int pals_tap_action(int moved_px, int x, int y)
{
    if (moved_px >= PAL_TAP || moved_px <= -PAL_TAP) return 2;   // a swipe browses, never picks
    if (y < PAL_Y - PAL_BIG / 2 || y > PAL_Y + PAL_BIG / 2) return 2;
    if (x > 233 + PAL_BIG / 2) return 1;
    if (x < 233 - PAL_BIG / 2) return -1;
    return 0;
}

bool pals_switch_fits(size_t free_now, size_t own_now, int new_w, int new_h)
{
    size_t need = (size_t)new_w * new_h * 2 * 2;
    return free_now + own_now >= need + PAL_SWITCH_FLOOR;
}

int pal_push_for(int h, int dy, int head_y, int top_min)
{
    int top = (h == 380 ? 466 - h + dy : (466 - h) / 2) + head_y;
    return top < top_min ? top_min - top : 0;
}

#include <math.h>
#include <string.h>

static inline int ink8(uint16_t c)   // the brightest of r, g, b, as 8 bits
{
    int r = c >> 11, g = (c >> 5) & 63, b = c & 31;
    r = r << 3 | r >> 2; g = g << 2 | g >> 4; b = b << 3 | b >> 2;
    return r > g ? (r > b ? r : b) : (g > b ? g : b);
}
#define INK(c) (ink8(c) > PAL_HEAD_INK)

bool pal_head_find(const uint16_t *px, int w, int h, pal_head_t *o)
{
    int top = -1;
    for (int y = 0; y < h && top < 0; y++) {
        int n = 0;
        for (int x = 0; x < w; x++) n += INK(px[y * w + x]);
        if (n >= PAL_HEAD_MIN) top = y;
    }
    if (top < 0) return false;
    int end = top + w / 4 < h ? top + w / 4 : h, x0 = -1, x1 = -1;
    for (int x = 0; x < w; x++) {
        int n = 0;
        for (int y = top; y < end && n < PAL_HEAD_MIN; y++) n += INK(px[y * w + x]);
        if (n >= PAL_HEAD_MIN) { if (x0 < 0) x0 = x; x1 = x; }
    }
    if (x0 < 0) return false;
    o->top = top; o->x0 = x0; o->x1 = x1;
    o->d = (x1 - x0 + 1) * 1.20f;
    o->cx = (x0 + x1) / 2.0f;
    o->cy = top - 0.04f * o->d + o->d / 2;
    return true;
}

// non-ink pixels joined to the frame's border (4 neighbours): sweeps down and up until nothing changes,
// no queue (a queue for a 466 px frame would need ~850 KB)
static void pal_head_outside(const uint16_t *px, int w, int h, uint8_t *bg)
{
    memset(bg, 0, (size_t)w * h);
    for (int x = 0; x < w; x++) { bg[x] = !INK(px[x]); bg[(h - 1) * w + x] = !INK(px[(h - 1) * w + x]); }
    for (int y = 0; y < h; y++) { bg[y * w] = !INK(px[y * w]); bg[y * w + w - 1] = !INK(px[y * w + w - 1]); }
    for (bool changed = true; changed;) {
        changed = false;
        for (int pass = 0; pass < 2; pass++) {
            int y0 = pass ? h - 2 : 1, y1 = pass ? 0 : h - 1, dy = pass ? -1 : 1;
            for (int y = y0; y != y1; y += dy) {
                uint8_t *row = bg + y * w, *near = bg + (y - dy) * w;
                const uint16_t *p = px + y * w;
                for (int x = 1; x < w - 1; x++)   // from the row before and the left
                    if (!row[x] && (near[x] || row[x - 1]) && !INK(p[x])) { row[x] = 1; changed = true; }
                for (int x = w - 2; x > 0; x--)   // and from the right
                    if (!row[x] && row[x + 1] && !INK(p[x])) { row[x] = 1; changed = true; }
            }
        }
    }
}

bool pal_head_bake(const uint16_t *px, int w, int h, uint8_t *bg, int T, uint8_t *out)
{
    pal_head_t hd;
    if (!pal_head_find(px, w, h, &hd)) return false;
    pal_head_outside(px, w, h, bg);
    uint16_t *dst = (uint16_t *)out;
    uint8_t *alpha = out + (size_t)T * T * 2;
    const int BR = PAL_HEAD_BG >> 16, BG = (PAL_HEAD_BG >> 8) & 255, BB = PAL_HEAD_BG & 255;
    const uint16_t card = (uint16_t)(((PAL_HEAD_CARD >> 19) & 31) << 11 | ((PAL_HEAD_CARD >> 10) & 63) << 5 | ((PAL_HEAD_CARD >> 3) & 31));
    const float k = hd.d / T, X0 = hd.cx + 0.5f - hd.d / 2, Y0 = hd.cy - hd.d / 2, R = T / 2.0f;
    for (int y = 0; y < T; y++) {
        int sy0 = (int)floorf(Y0 + y * k), sy1 = (int)floorf(Y0 + (y + 1) * k);
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int x = 0; x < T; x++) {
            float fx = x + 0.5f - R, fy = y + 0.5f - R;
            float cov = R + 0.5f - sqrtf(fx * fx + fy * fy);   // round edge, one pixel soft
            uint8_t a = cov <= 0 ? 0 : cov >= 1 ? 255 : (uint8_t)(cov * 255);
            alpha[y * T + x] = a;
            if (!a) { dst[y * T + x] = card; continue; }
            int sx0 = (int)floorf(X0 + x * k), sx1 = (int)floorf(X0 + (x + 1) * k);
            if (sx1 <= sx0) sx1 = sx0 + 1;
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (int sy = sy0; sy < sy1; sy++)
                for (int sx = sx0; sx < sx1; sx++, n++) {
                    if (sx < 0 || sy < 0 || sx >= w || sy >= h || bg[sy * w + sx]) { r += BR; g += BG; b += BB; continue; }
                    uint16_t c = px[sy * w + sx];
                    int cr = c >> 11, cg = (c >> 5) & 63, cb = c & 31;
                    r += cr << 3 | cr >> 2; g += cg << 2 | cg >> 4; b += cb << 3 | cb >> 2;
                }
            r = (r + n / 2) / n; g = (g + n / 2) / n; b = (b + n / 2) / n;
            dst[y * T + x] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
        }
    }
    return true;
}

int pal_fallback_pick(const char *const *names, int n)
{
    int best = -1;
    for (int i = 0; i < n; i++) {
        const char *d = names[i];
        if (!d || !d[0] || d[0] == '.' || strchr(d, '.')) continue;
        if (!strcmp(d, PAL_FALLBACK)) return i;
        if (best < 0 || strcmp(d, names[best]) < 0) best = i;
    }
    return best;
}

bool pals_res_claim(bool have, int owner, bool busy, int dist, bool light)
{
    return have && owner < 0 && !busy && dist == 0 && !light;
}
