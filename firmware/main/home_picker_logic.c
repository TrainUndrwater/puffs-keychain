#include "home_picker_logic.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

static int imax(int a, int b) { return a > b ? a : b; }
static int imin(int a, int b) { return a < b ? a : b; }
static int iabs(int a) { return a < 0 ? -a : a; }
static bool lit(uint16_t c) { return (c >> 11) > 3 || ((c >> 5) & 63) > 7 || (c & 31) > 3; }   // as voicechat_face.c

static inline uint32_t spread(uint16_t p) { return (p | (uint32_t)p << 16) & 0x07E0F81Fu; }
static inline uint16_t fold(uint32_t v) { v &= 0x07E0F81Fu; return (uint16_t)(v | v >> 16); }
static uint16_t mix(uint16_t dst, uint16_t src, int a)   // a: 0..256 of src
{
    int k = a >> 3;
    if (k >= 32) return src;
    if (k <= 0) return dst;
    return fold((spread(dst) * (uint32_t)(32 - k) + spread(src) * (uint32_t)k) >> 5);
}
static uint16_t grey(const hp_clock_t *c, int y)   // home's gradient at ink row y (voicechat_face.c grey_at)
{
    int t = c->y1 > c->y0 ? (y - c->y0) * 256 / (c->y1 - c->y0) : 0;
    t = t < 0 ? 0 : t > 256 ? 256 : t;
    int r = (int)(((c->top >> 16) & 255) * (256 - t) + ((c->bot >> 16) & 255) * t) >> 8;
    int g = (int)(((c->top >> 8) & 255) * (256 - t) + ((c->bot >> 8) & 255) * t) >> 8;
    int b = (int)((c->top & 255) * (256 - t) + (c->bot & 255) * t) >> 8;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}
static int half_at(float r, int dy)   // the disc's half width on a row (-1: not on it)
{
    float d = r * r - (float)dy * dy;
    return d < 0 ? -1 : (int)sqrtf(d);
}
// the ring and the disc's soft edge on one row: only its last few pixels at each side are looked at
static void edge_row(uint16_t *row, int bx, int x1, int x2, int cx, int dy, float r, int ring)
{
    if (ring <= 0) return;
    int out = half_at(r + 0.5f, dy), in = half_at(r - HP_RING - 0.5f, dy);
    if (out < 0) return;
    for (int s = -1; s <= 1; s += 2)
        for (int d = in + 1 > 0 ? in + 1 : (s < 0 ? 1 : 0); d <= out; d++) {
            int x = cx + s * d;
            if (x < x1 || x > x2) continue;
            float q = sqrtf((float)d * d + (float)dy * dy);
            float o = r + 0.5f - q, i = q - (r - HP_RING - 0.5f);   // cover from the outside, from the inside
            o = o < 0 ? 0 : o > 1 ? 1 : o;
            i = i < 0 ? 0 : i > 1 ? 1 : i;
            uint16_t *p = row + (x - bx);
            if (o < 1) *p = mix(0, *p, (int)(o * 256));
            *p = mix(*p, HP_RING_COL, (int)(o * i * (float)ring));
        }
}

#define FX 16
void hp_shade_make(const hp_clock_t *c, uint8_t *out, uint8_t *tmp)
{
    int n = HP_SHADE_W * HP_SHADE_H;
    memset(out, 0, (size_t)n);
    if (!c->a) return;
    for (int y = 0; y < HP_SHADE_H * 4; y++) {   // the ink's cover of each cell, a pixel in four
        int iy = y - 2 - c->y;   // (2 px down, as the mockup's)
        if ((y & 1) || iy < 0 || iy >= c->h) continue;
        const uint8_t *a = c->a + (size_t)iy * c->w;
        for (int ix = 0; ix < c->w; ix += 2) {
            int x = (c->x + ix) / 4, v;
            if (x < 0 || x >= HP_SHADE_W) continue;
            uint8_t *o = out + (y / 4) * HP_SHADE_W + x;
            v = *o + a[ix] / 4;
            *o = (uint8_t)(v > 255 ? 255 : v);
        }
    }
    for (int pass = 0; pass < 2; pass++) {   // 5 cells wide, twice each way: ~18 px soft
        for (int way = 0; way < 2; way++) {
            int st = way ? HP_SHADE_W : 1, len = way ? HP_SHADE_H : HP_SHADE_W;
            memcpy(tmp, out, (size_t)n);
            for (int i = 0; i < n; i++) {
                int at = way ? i / HP_SHADE_W : i % HP_SHADE_W, sum = 0;
                for (int d = -2; d <= 2; d++) if (at + d >= 0 && at + d < len) sum += tmp[i + d * st];
                out[i] = (uint8_t)(sum / 5);
            }
        }
    }
    for (int i = 0; i < n; i++) out[i] = (uint8_t)(out[i] * HP_SHADE_MAX / 255);
}
// one row's shadow: glass x1..x2 (hx: home's column at x1, 16.16), home row hy
static void shade_row(uint16_t *p, int n, int64_t hx, int64_t step, int hy, const uint8_t *shade)
{
    if (hy < 0 || hy >= (HP_SHADE_H - 1) * 4) return;
    const uint8_t *a = shade + (size_t)(hy >> 2) * HP_SHADE_W, *b = a + HP_SHADE_W;
    int v = hy & 3;
    for (; n--; p++, hx += step) {
        int x = (int)(hx >> FX);
        if (x < 0 || x >= (HP_SHADE_W - 1) * 4) continue;
        int i = x >> 2, u = x & 3;
        if (!(a[i] | a[i + 1] | b[i] | b[i + 1])) continue;
        int s = ((a[i] * (4 - u) + a[i + 1] * u) * (4 - v) + (b[i] * (4 - u) + b[i + 1] * u) * v) >> 4;
        *p = fold((spread(*p) * (uint32_t)(32 - (s >> 3))) >> 5);
    }
}
void hp_over(uint16_t *dst, int stride, int bx, int by, hp_rect_t clip, const hp_clock_t *c)
{
    for (int y = clip.y1; y <= clip.y2; y++) {
        uint16_t *row = dst + (size_t)(y - by) * stride;
        if (c->shade) shade_row(row + (clip.x1 - bx), clip.x2 - clip.x1 + 1, (int64_t)clip.x1 << FX, 1 << FX, y, c->shade);
        int iy = y - c->y;
        if (!c->a || iy < 0 || iy >= c->h) continue;
        const uint8_t *al = c->a + (size_t)iy * c->w;
        uint16_t col = grey(c, iy);
        for (int x = imax(clip.x1, c->x); x <= imin(clip.x2, c->x + c->w - 1); x++) {
            int v = al[x - c->x];
            if (v) row[x - bx] = v >= 252 ? col : mix(row[x - bx], col, v + 1);
        }
    }
}

// glass pixel -> home, 16.16: home = 233 + (glass - middle) * 256 / k
void hp_draw(uint16_t *dst, int stride, int bx, int by, hp_rect_t clip, const hp_face_t *f, const hp_clock_t *c, int cx, int cy,
             int k, int ring, bool smooth)
{
    if (k <= 0) return;
    float r = 233.0f * k / 256;
    int ri = (int)r;
    int cx1 = imax(clip.x1, cx - ri), cx2 = imin(clip.x2, cx + ri);
    int cy1 = imax(clip.y1, cy - ri), cy2 = imin(clip.y2, cy + ri);
    if (cx1 > cx2 || cy1 > cy2) return;
    bool face = f && f->px && f->w > 1 && f->h > 1 && f->scale > 0;
    int64_t hstep = (256LL << FX) / k;                                    // home px a glass px
    int64_t fstep = face ? hstep * 256 / f->scale : 0;                    // frame px a glass px
    bool avg = smooth && fstep > (5 << FX) / 4;
    int over = avg ? 1 : 0;
    // frame column of glass column x: fx0 + (x - cx) * fstep
    int64_t fx0 = face ? (int64_t)f->cx * (1 << FX) - (int64_t)f->dx * (1 << FX) * 256 / f->scale + (1 << (FX - 1)) : 0;
    int64_t fy0 = face ? (int64_t)f->y0 * (1 << FX) + (int64_t)(233 - f->top) * (1 << FX) * 256 / f->scale + (1 << (FX - 1)) : 0;

    // the clock: cut off above the face's outline, a column at a time (voicechat_face.c clock_draw_cb)
    bool clock = c && c->a && c->w > 0 && c->h > 0;
    int ky1 = 0, ky2 = -1, kx1 = 0, kx2 = -1;
    int16_t cut[466];   // the home row the face begins at in this column
    if (clock) {
        kx1 = imax(cx1, cx + (c->x - 233) * k / 256 - 1);
        kx2 = imin(cx2, cx + (c->x + c->w - 233) * k / 256 + 1);
        ky1 = imax(cy1, cy + (c->y - 233) * k / 256 - 1);
        ky2 = imin(cy2, cy + (c->y + c->h - 233) * k / 256 + 1);
        if (kx2 - kx1 >= 466) kx2 = kx1 + 465;
        if (ky1 <= ky2 && kx1 <= kx2) {
            int left = kx2 - kx1 + 1;
            for (int i = 0; i < left; i++) cut[i] = 466;
            if (face && !f->over) {
                int foot = 233 + (int)(((ky2 - cy) * hstep) >> FX);   // the lowest home row asked for
                int e = imin(f->h, f->y0 + (foot + 1 - f->top) * 256 / f->scale + 2);   // (a row over: cut[] rounds down)
                for (int sy = imax(0, f->y0 - 8); sy < e && left; sy++) {
                    const uint16_t *s = f->px + (size_t)sy * f->w;
                    int16_t at = (int16_t)(f->top + (sy - f->y0) * f->scale / 256);
                    for (int i = 0; i <= kx2 - kx1; i++) {
                        if (cut[i] != 466) continue;
                        int sx = (int)((fx0 + (int64_t)(kx1 + i - cx) * fstep) >> FX);
                        if (sx >= 0 && sx < f->w && lit(s[sx])) { cut[i] = at; left--; }
                    }
                }
            }
        }
    }
    for (int y = cy1; y <= cy2; y++) {
        int half = half_at(r, y - cy);
        if (half < 0) continue;
        int x1 = imax(cx1, cx - half), x2 = imin(cx2, cx + half);
        if (x1 > x2) continue;
        uint16_t *row = dst + (size_t)(y - by) * stride;
        int a = x2 + 1, b = x2;   // the columns the face's frame covers
        int64_t fy = fy0 + (int64_t)(y - cy) * fstep;
        int sy = (int)(fy >> FX);
        if (face && fy >= 0 && sy + over < f->h) {
            int64_t lo = -fx0, hi = ((int64_t)(f->w - over) << FX) - 1 - fx0;   // lo <= (x - cx) * fstep <= hi
            a = cx + (int)(lo >= 0 ? (lo + fstep - 1) / fstep : -((-lo) / fstep));
            b = cx + (int)(hi >= 0 ? hi / fstep : -((-hi + fstep - 1) / fstep));
            a = imax(a, x1);
            b = imin(b, x2);
        }
        if (a > b) { a = x2 + 1; b = x2; }
        if (a > x1) memset(row + (x1 - bx), 0, (size_t)(a - x1) * 2);
        if (b < x2) memset(row + (b + 1 - bx), 0, (size_t)(x2 - b) * 2);
        if (a <= b) {
            const uint16_t *s = f->px + (size_t)sy * f->w, *t = s + f->w;
            uint16_t *p = row + (a - bx);
            uint32_t fx = (uint32_t)(fx0 + (int64_t)(a - cx) * fstep), st = (uint32_t)fstep;
            int n = b - a + 1;
            if (!avg && st == 1u << FX) memcpy(p, s + (fx >> FX), (size_t)n * 2);   // home's own size: as it is
            else if (!avg) for (; n--; fx += st) *p++ = s[fx >> FX];
            else for (; n--; fx += st) {
                uint32_t i = fx >> FX;
                uint32_t v = spread(s[i]) + spread(s[i + 1]) + spread(t[i]) + spread(t[i + 1]);
                *p++ = v ? fold(v >> 2) : 0;
            }
        }
        if (clock && face && f->over && c->shade)
            shade_row(row + (x1 - bx), x2 - x1 + 1, (233LL << FX) + (int64_t)(x1 - cx) * hstep, hstep, 233 + (int)(((y - cy) * hstep) >> FX), c->shade);
        if (y >= ky1 && y <= ky2) {
            int hy = 233 + (int)(((y - cy) * hstep) >> FX), iy = hy - c->y;   // (>> of a negative: down, as wanted)
            if (iy >= 0 && iy < c->h) {
                const uint8_t *al = c->a + (size_t)iy * c->w, *al2 = smooth && k < 224 && iy + 1 < c->h ? al + c->w : al;
                int nx = smooth && k < 224 ? 1 : 0;
                uint16_t col = grey(c, iy);
                for (int x = imax(x1, kx1); x <= imin(x2, kx2); x++) {
                    if (hy >= cut[x - kx1]) continue;
                    int ix = 233 + (int)(((x - cx) * hstep) >> FX) - c->x;
                    if (ix < 0 || ix + nx >= c->w) continue;
                    int v = nx ? (al[ix] + al[ix + 1] + al2[ix] + al2[ix + 1]) >> 2 : al[ix];
                    if (!v) continue;
                    uint16_t *p = row + (x - bx);
                    *p = v >= 252 ? col : mix(*p, col, v + 1);
                }
            }
        }
        edge_row(row, bx, x1, x2, cx, y - cy, r, ring);
    }
}

void hp_zoom(uint16_t *dst, int stride, int bx, int by, hp_rect_t clip, const uint16_t *home, int cx, int cy, int k, int ring)
{
    if (k <= 0) return;
    float r = 233.0f * k / 256;
    int ri = (int)r;
    uint32_t st = (uint32_t)((256u << FX) / (uint32_t)k);
    for (int y = imax(clip.y1, cy - ri); y <= imin(clip.y2, cy + ri); y++) {
        int half = half_at(r, y - cy);
        int x1 = imax(clip.x1, cx - half), x2 = imin(clip.x2, cx + half);
        int hy = 233 + (int)(((int64_t)(y - cy) * st) >> FX);
        if (half < 0 || x1 > x2 || hy < 0 || hy > 465) continue;
        const uint16_t *s = home + (size_t)hy * 466;
        uint16_t *row = dst + (size_t)(y - by) * stride, *p = row + (x1 - bx);
        int64_t f0 = ((int64_t)233 << FX) + (int64_t)(x1 - cx) * st;
        int n = x2 - x1 + 1;
        while (n > 0 && f0 < 0) { *p++ = 0; f0 += st; n--; }
        uint32_t fx = (uint32_t)f0;
        n = imin(n, (int)((((uint32_t)466 << FX) - 1 - fx) / st) + 1);
        if (st == 1u << FX) memcpy(p, s + (fx >> FX), (size_t)n * 2);
        else {
            for (; n >= 4; n -= 4, p += 4) {   // the zoom's whole work: four at a time
                p[0] = s[fx >> FX]; fx += st;
                p[1] = s[fx >> FX]; fx += st;
                p[2] = s[fx >> FX]; fx += st;
                p[3] = s[fx >> FX]; fx += st;
            }
            for (; n-- > 0; fx += st) *p++ = s[fx >> FX];
        }
        edge_row(row, bx, x1, x2, cx, y - cy, r, ring);
    }
}

void hp_draw_empty(uint16_t *dst, int stride, int bx, int by, hp_rect_t clip, int cx, int cy, int k)
{
    float r = 233.0f * k / 256;
    for (int y = imax(clip.y1, cy - (int)r); y <= imin(clip.y2, cy + (int)r); y++) {
        int half = half_at(r, y - cy);
        int x1 = imax(clip.x1, cx - half), x2 = imin(clip.x2, cx + half);
        if (half < 0 || x1 > x2) continue;
        uint16_t *row = dst + (size_t)(y - by) * stride;
        memset(row + (x1 - bx), 0, (size_t)(x2 - x1 + 1) * 2);
        edge_row(row, bx, x1, x2, cx, y - cy, r, 256);
    }
}

void hp_blit(uint16_t *dst, int stride, int bx, int by, hp_rect_t clip, const uint16_t *card, int cx, int cy)
{
    for (int y = imax(clip.y1, cy - HP_R); y <= imin(clip.y2, cy + HP_R); y++) {
        int half = half_at(233.0f * HP_K / 256, y - cy);
        int x1 = imax(clip.x1, cx - half), x2 = imin(clip.x2, cx + half);
        if (half < 0 || x1 > x2) continue;
        memcpy(dst + (size_t)(y - by) * stride + (x1 - bx), card + (size_t)(y - cy + HP_BOX / 2) * HP_BOX + (x1 - cx + HP_BOX / 2),
               (size_t)(x2 - x1 + 1) * 2);
    }
}

hp_rect_t hp_box(const hp_face_t *f, int x0, int y0, int x1, int y1, int cx, int cy, int k)
{
    float g = (float)f->scale / 256 * k / 256;
    hp_rect_t r;
    r.x1 = cx + (int)floorf((x0 - f->cx) * g + f->dx * (float)k / 256) - 2;
    r.x2 = cx + (int)ceilf((x1 - f->cx) * g + f->dx * (float)k / 256) + 2;
    r.y1 = cy + (int)floorf((y0 - f->y0) * g + (f->top - 233) * (float)k / 256) - 2;
    r.y2 = cy + (int)ceilf((y1 - f->y0) * g + (f->top - 233) * (float)k / 256) + 2;
    return r;
}

hp_why_t hp_refuse(int x0, int y0, int mg)
{
    int dx = x0 - 233, dy = y0 - 233, r = 233 - HP_EDGE_PX;
    if (dx * dx + dy * dy > r * r) return HP_AT_EDGE;
    return mg > HP_CASE_MG ? HP_CARRIED : HP_FINE;
}
hp_hold_t hp_hold(int ms_down, int dx, int dy, int drift, bool allowed)
{
    if (!allowed || iabs(dx) >= HP_MOVE_PX || iabs(dy) >= HP_MOVE_PX) return HP_OFF;
    return ms_down >= HP_HOLD_MS && drift < HP_STILL_PX ? HP_OPEN : HP_WAIT;
}

int hp_let_go(int go, int moved, int x0, int y0)
{
    if (iabs(moved) >= HP_MOVE_PX) return -go;   // the finger went left: the next one comes
    int dx = x0 - HP_CX, dy = y0 - HP_CY;
    if (dx * dx + dy * dy <= HP_R * HP_R) return HP_PICK;
    if (iabs(dy) <= HP_R && dx < -HP_R) return -1;   // the one peeking in at that side
    if (iabs(dy) <= HP_R && dx > HP_R) return 1;
    return 0;
}

#define MAG_R 56.0f    // the pull reaches this far
#define MAG_A 11.0f    // ... and is this strong
float hp_magnet(float x) { return fabsf(x) >= MAG_R ? x : x - MAG_A * sinf((float)M_PI * x / MAG_R); }
float hp_magnet_back(float place)
{
    if (fabsf(place) >= MAG_R) return place;
    float lo = -MAG_R, hi = MAG_R;   // (it only ever rises)
    for (int i = 0; i < 16; i++) { float m = (lo + hi) / 2; if (hp_magnet(m) < place) lo = m; else hi = m; }
    return (lo + hi) / 2;
}
int hp_rest(float place, float v)
{
    float at = place + v * 120, far = 0.32f * HP_PITCH;
    return at < -far ? 1 : at > far ? -1 : 0;   // the row went left: the next one
}
int hp_pitch(int k) { return HP_PITCH + imax(0, k - HP_K) * 8 / 5; }
int hp_next(int i, int by, int n) { return n > 0 ? ((i + by) % n + n) % n : 0; }
