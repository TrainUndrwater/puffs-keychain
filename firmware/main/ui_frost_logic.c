// The clear glass's sums (ui_frost_logic.h)
#include "ui_frost_logic.h"
#include <math.h>
#include <string.h>

size_t uf_bytes(int w, int h) { return (size_t)UF_BYTES(w, h); }

void uf_init(uf_glass_t *g, int w, int h, uint8_t *mem)
{
    memset(g, 0, sizeof(*g));
    g->w = w;
    g->h = h;
    g->hw = UF_HALF(w);
    g->hh = UF_HALF(h);
    size_t n = (size_t)g->hw * g->hh;
    g->cap = (uint16_t *)mem;   // first: 2-byte aligned
    g->res = mem + 2 * n;
    g->line = g->res + 3 * n;
    memset(g->cap, 0, 2 * n);
    g->lo = g->hh;
    g->hi = -1;
    g->fresh = true;
}

void uf_set_pic(uf_glass_t *g, uint16_t *pic) { g->pic = pic; g->baked = false; }
void uf_set_span(uf_glass_t *g, int16_t *span) { g->span = span; g->baked = false; }

void uf_hole(int w, int h, int *x0, int *x1)
{
    // straight above and below the middle: a pixel's distance from the shape's spine is its row's, at most
    // h/2 - 0.5 from the centre line, so its coverage is whole (rows 0 and h-1 included)
    *x0 = h / 2;
    *x1 = w - h / 2 - 1;
}

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static inline uint16_t pack565(int R, int G, int B)
{
    R = (R + 4) >> 3; G = (G + 2) >> 2; B = (B + 4) >> 3;
    return (uint16_t)((R > 31 ? 31 : R) << 11 | (G > 63 ? 63 : G) << 5 | (B > 31 ? 31 : B));
}

// the half-size half rows around full row y, mixed (1:3) into line (3 bytes a half column), as uf_composite does
static void stretch_row(const uf_glass_t *g, int y, int Xlo, int Xhi)
{
    size_t n = (size_t)g->hw * g->hh;
    int Ya = (y & 1) ? (y - 1) / 2 : y / 2 - 1, wa = (y & 1) ? 3 : 1;
    int Yb = clampi(Ya + 1, 0, g->hh - 1);
    Ya = clampi(Ya, 0, g->hh - 1);
    for (int c = 0; c < 3; c++) {
        const uint8_t *ra = g->res + c * n + (size_t)Ya * g->hw, *rb = g->res + c * n + (size_t)Yb * g->hw;
        for (int X = Xlo; X <= Xhi; X++) g->line[3 * X + c] = (uint8_t)((wa * ra[X] + (4 - wa) * rb[X] + 2) >> 2);
    }
}

static inline uint16_t avg565(uint16_t a, uint16_t b)
{
    // per channel, rounded down: (a & b) + ((a ^ b) >> 1) with the channels' low bits masked off
    return (uint16_t)((a & b) + (((a ^ b) & 0xF7DE) >> 1));
}

bool uf_capture(uf_glass_t *g, const uint16_t *px, int stride, int x0, int y0, int x1, int y1)
{
    bool changed = false;
    int X0 = (x0 + 1) / 2, X1 = x1 / 2;   // half columns whose left pixel 2X is in the strip
    for (int y = y0 + (y0 & 1); y <= y1; y += 2) {
        int Y = y / 2;
        if (Y >= g->hh) break;
        const uint16_t *r = px + (size_t)(y - y0) * stride - x0;
        uint16_t *c = g->cap + (size_t)Y * g->hw;
        for (int X = X0; X <= X1 && X < g->hw; X++) {
            int a = 2 * X, b = a + 1 <= x1 ? a + 1 : a;
            // A pair cut by the strip's right edge is left as it was: its left pixel alone isn't the pair's average, so
            // every waveform frame over a still chat "changed" the glass, which then blurred and redrew the whole bar,
            // whose capture changed it back: a blur every 60 ms for a whole call. (Never seen yet: it takes what it can.)
            if (b == a && a + 1 < g->w && !g->fresh) continue;
            uint16_t v = avg565(r[a], r[b]);
            if (c[X] != v) { c[X] = v; changed = true; }
        }
        if (Y < g->lo) { g->lo = Y; changed = true; }
        if (Y > g->hi) { g->hi = Y; changed = true; }
    }
    if (changed) g->stale = true;
    return changed;
}

// one box pass along n values step apart, radius b, edges clamped (what's in the box)
static void box8(uint8_t *v, int n, int step, int b, uint8_t *line)
{
    for (int i = 0; i < n; i++) line[i] = v[(size_t)i * step];
    int sum = 0;
    for (int k = -b; k <= b; k++) sum += line[k < 0 ? 0 : (k >= n ? n - 1 : k)];
    uint32_t inv = (1u << 16) / (uint32_t)(2 * b + 1);
    for (int i = 0; i < n; i++) {
        v[(size_t)i * step] = (uint8_t)(((uint32_t)sum * inv + 32768) >> 16);
        int out = i - b, in = i + b + 1;
        sum += line[in >= n ? n - 1 : in] - line[out < 0 ? 0 : out];
    }
}

static inline uint8_t div255(int v) { return (uint8_t)(((v + 128) * 257) >> 16); }

// the glass stretched back to full size into pic (no rim)
static void pic_fill(uf_glass_t *g)
{
    int hw = g->hw;
    for (int y = 0; y < g->h; y++) {
        stretch_row(g, y, 0, hw - 1);
        uint16_t *o = g->pic + (size_t)y * g->w;
        for (int x = 0; x < g->w; x++) {
            int Xa = (x & 1) ? (x - 1) / 2 : x / 2 - 1, ua = (x & 1) ? 3 : 1;
            int Xb = clampi(Xa + 1, 0, hw - 1);
            Xa = clampi(Xa, 0, hw - 1);
            const uint8_t *pa = g->line + 3 * Xa, *pb = g->line + 3 * Xb;
            o[x] = pack565((ua * pa[0] + (4 - ua) * pb[0] + 2) >> 2, (ua * pa[1] + (4 - ua) * pb[1] + 2) >> 2,
                           (ua * pa[2] + (4 - ua) * pb[2] + 2) >> 2);
        }
    }
    g->baked = false;
}

void uf_blur(uf_glass_t *g, const uf_look_t *k)
{
    int hw = g->hw, hh = g->hh;
    size_t n = (size_t)hw * hh;
    if (g->lo > g->hi) return;   // nothing seen yet
    if (g->fresh) {              // the first frame: what isn't drawn yet takes its nearest drawn row
        for (int Y = 0; Y < g->lo; Y++) memcpy(g->cap + (size_t)Y * hw, g->cap + (size_t)g->lo * hw, 2 * hw);
        for (int Y = g->hi + 1; Y < hh; Y++) memcpy(g->cap + (size_t)Y * hw, g->cap + (size_t)g->hi * hw, 2 * hw);
    }
    uint8_t *P[3] = { g->res, g->res + n, g->res + 2 * n };
    for (size_t i = 0; i < n; i++) {
        uint16_t p = g->cap[i];
        int r = p >> 11, gg = (p >> 5) & 63, b = p & 31;
        P[0][i] = (uint8_t)(r << 3 | r >> 2);
        P[1][i] = (uint8_t)(gg << 2 | gg >> 4);
        P[2][i] = (uint8_t)(b << 3 | b >> 2);
    }
    int b = k->blur / 2;
    for (int pass = 0; pass < 2 && b > 0; pass++)
        for (int c = 0; c < 3; c++) {
            for (int Y = 0; Y < hh; Y++) box8(P[c] + (size_t)Y * hw, hw, 1, b, g->line);
            for (int X = 0; X < hw; X++) box8(P[c] + X, hh, hw, b, g->line);
        }
    int a = k->tint_a, ia = 255 - a;
    int t[3] = { (k->tint >> 11) << 3, ((k->tint >> 5) & 63) << 2, (k->tint & 31) << 3 };
    for (int c = 0; c < 3; c++) {
        int ta = t[c] * a;
        for (size_t i = 0; i < n; i++) P[c][i] = div255(P[c][i] * ia + ta);
    }
    if (g->pic) pic_fill(g);   // stretched back once here, not in every strip of every frame
    g->fresh = false;
    g->stale = false;
}

bool uf_may_blur(bool whole_refresh) { return whole_refresh; }

bool uf_pic_refill(uf_glass_t *g)
{
    if (!g->pic || g->fresh || g->lo > g->hi) return false;
    pic_fill(g);
    return true;
}

// the shape's sums for one composite (the same floats in every pass, so a baked pixel is the one it replaces)
typedef struct {
    float r, cy, cx, half, out2, in2;
    int ia;            // 255 - tint_a
    int ta[3];         // the tint, 8 bit, times tint_a
} shape_t;

static void shape_init(shape_t *S, int w, int h, int show_w, const uf_look_t *k)
{
    S->r = h * 0.5f;
    S->cy = h * 0.5f;
    S->cx = (w - show_w) + show_w * 0.5f;
    S->half = (show_w - h) * 0.5f;
    S->out2 = (S->r + 0.5f) * (S->r + 0.5f);
    float in_r = S->r - 2.5f;
    S->in2 = in_r > 0 ? in_r * in_r : 0;
    int a = k->tint_a;
    S->ia = 255 - a;
    S->ta[0] = ((k->tint >> 11) << 3) * a;
    S->ta[1] = (((k->tint >> 5) & 63) << 2) * a;
    S->ta[2] = ((k->tint & 31) << 3) * a;
}

// the row's inside, clear of the rim (ia0 > ia1: none): no distance worked out there (most of the shape)
static void shape_inside(const shape_t *S, float dy2, int x1, int *ia0, int *ia1)
{
    *ia0 = x1 + 1;
    *ia1 = x1;
    if (dy2 < S->in2) {
        float sp = S->half + sqrtf(S->in2 - dy2);
        *ia0 = (int)ceilf(S->cx - sp - 0.5f);
        *ia1 = (int)floorf(S->cx + sp - 0.5f);
    }
}

// one pixel outside the row copy: v the glass (8 bit; NULL: the flat tint over o), o what's under it. Returns false
// outside the shape (o stays). *whole: its coverage is whole, so it doesn't depend on o.
static bool shape_px(const shape_t *S, const uf_look_t *k, int x, float dy, float dy2, bool inner, const int *vg,
                     uint16_t o, uint16_t *out, bool *whole)
{
    float d2 = 0;
    if (!inner) {
        float ax = fabsf(x + 0.5f - S->cx) - S->half;
        if (ax < 0) ax = 0;
        d2 = ax * ax + dy2;
        if (d2 >= S->out2) return false;
    }
    int o8[3] = { (o >> 11) << 3, ((o >> 5) & 63) << 2, (o & 31) << 3 };
    int v[3];
    for (int c = 0; c < 3; c++) v[c] = vg ? vg[c] : div255(o8[c] * S->ia + S->ta[c]);
    *whole = vg != NULL;
    if (!inner && d2 > S->in2) {   // the edge: the rim, and the shape's own anti-aliasing
        float d = sqrtf(d2), e = S->r - d;
        float cov = e + 0.5f, rim = 2.0f - e;   // the rim: the outer 1.5 px
        cov = cov < 0 ? 0 : cov > 1 ? 1 : cov;
        rim = rim < 0 ? 0 : rim > 1 ? 1 : rim;
        if (cov < 1) *whole = false;
        float top = dy < 0 && d > 0 ? -dy / d : 0;   // 1 along the top edge, 0 at the sides and below
        float f = rim * (k->rim_a + (k->rim_top_a - k->rim_a) * top * top) / 255.0f;
        for (int c = 0; c < 3; c++) {
            float m = v[c] + (255 - v[c]) * f;
            v[c] = (int)(o8[c] + (m - o8[c]) * cov + 0.5f);
        }
    }
    int R = (v[0] + 4) >> 3, G = (v[1] + 2) >> 2, B = (v[2] + 4) >> 3;
    *out = (uint16_t)((R > 31 ? 31 : R) << 11 | (G > 63 ? 63 : G) << 5 | (B > 31 ? 31 : B));
    return true;
}

static inline void unpack8(uint16_t q, int *v)
{
    v[0] = (q >> 11) << 3 | (q >> 13); v[1] = ((q >> 5) & 63) << 2 | ((q >> 9) & 3); v[2] = (q & 31) << 3 | ((q >> 2) & 7);
}

// The rim into pic, once per blur (27 Dec, talkbar TE: over a playing face the bar's ~2,500 rim pixels were worked
// out in float in every frame): each row's pixels of whole coverage become what uf_composite would draw there, and
// span keeps their first and last column. The thin ring outside them still mixes with what's under it.
static void bake(uf_glass_t *g, const uf_look_t *k)
{
    shape_t S;
    shape_init(&S, g->w, g->h, g->w, k);
    for (int y = 0; y < g->h; y++) {
        uint16_t *row = g->pic + (size_t)y * g->w;
        float dy = y + 0.5f - S.cy, dy2 = dy * dy;
        int ia0, ia1, lo = g->w, hi = -1;
        shape_inside(&S, dy2, g->w - 1, &ia0, &ia1);
        for (int x = 0; dy2 < S.out2 && x < g->w; x++) {
            if (x >= ia0 && x <= ia1) {   // the inside: copied as it is
                if (x < lo) lo = x;
                hi = x = ia1;
                continue;
            }
            int v[3];
            uint16_t q;
            bool whole;
            unpack8(row[x], v);
            if (!shape_px(&S, k, x, dy, dy2, false, v, 0, &q, &whole) || !whole) continue;
            row[x] = q;
            if (x < lo) lo = x;
            if (x > hi) hi = x;
        }
        // (whole coverage is one run a row: the shape is convex)
        g->span[2 * y] = (int16_t)lo;
        g->span[2 * y + 1] = (int16_t)hi;
    }
    g->baked = true;
}

void uf_composite(uf_glass_t *g, uint16_t *px, int stride, int x0, int y0, int x1, int y1,
                  int w, int h, int show_w, const uf_look_t *k)
{
    bool have = g && !g->fresh && g->w == w && g->h == h;
    if (show_w < h) show_w = h;
    if (show_w > w) show_w = w;
    if (have && g->pic && g->span) {
        if (show_w == w && !g->baked) bake(g, k);        // the whole shape: its rim in pic
        else if (show_w != w && g->baked) pic_fill(g);   // widening (the join): pic without the rim again
    }
    bool baked = have && g->pic && g->span && g->baked;
    shape_t S;
    shape_init(&S, w, h, show_w, k);
    int hw = have ? g->hw : 0;
    for (int y = y0; y <= y1; y++) {
        uint16_t *row = px + (size_t)(y - y0) * stride - x0;
        float dy = y + 0.5f - S.cy, dy2 = dy * dy;
        if (dy2 >= S.out2) continue;
        int Xlo = 0, Xhi = 0;
        const uint16_t *pic = have && g->pic ? g->pic + (size_t)y * w : NULL;
        if (have && !pic) {   // this row's glass, half size, the two half rows around it mixed (1:3)
            Xlo = clampi(x0 / 2 - 1, 0, hw - 1);
            Xhi = clampi(x1 / 2 + 1, 0, hw - 1);
            stretch_row(g, y, Xlo, Xhi);
        }
        int ia0, ia1;
        shape_inside(&S, dy2, x1, &ia0, &ia1);
        int f0 = ia0 > x0 ? ia0 : x0, f1 = ia1 < x1 ? ia1 : x1;   // the inside, blurred: a tight loop
        if (baked) {   // the inside and the whole-coverage rim: one copy
            f0 = g->span[2 * y] > x0 ? g->span[2 * y] : x0;
            f1 = g->span[2 * y + 1] < x1 ? g->span[2 * y + 1] : x1;
        }
        if (pic && f0 <= f1) {
            memcpy(row + f0, pic + f0, (size_t)(f1 - f0 + 1) * 2);   // the inside: a copy
        } else if (have && f0 <= f1) {
            const uint8_t *L = g->line;
            for (int x = f0; x <= f1; x++) {
                int Xa = (x - 1) >> 1, ua = (x & 1) ? 3 : 1, ub = 4 - ua;   // x/2 - 1 (even) or (x - 1)/2 (odd)
                const uint8_t *pa = L + 3 * Xa, *pb = pa + 3;   // (inside the rim: never past the row's ends)
                int R = (ua * pa[0] + ub * pb[0] + 2) >> 2, G = (ua * pa[1] + ub * pb[1] + 2) >> 2, B = (ua * pa[2] + ub * pb[2] + 2) >> 2;
                row[x] = (uint16_t)(((R + 4) >> 3 > 31 ? 31 : (R + 4) >> 3) << 11 | ((G + 2) >> 2 > 63 ? 63 : (G + 2) >> 2) << 5 |
                                    ((B + 4) >> 3 > 31 ? 31 : (B + 4) >> 3));
            }
        } else {
            f1 = f0 - 1;
        }
        for (int x = x0; x <= x1; x++) {
            if (x >= f0 && x <= f1) { x = f1; continue; }   // (done above)
            bool inner = x >= ia0 && x <= ia1, whole;
            int v[3], *vg = v;
            if (pic) {
                unpack8(pic[x], v);
            } else if (have) {
                int Xa = (x & 1) ? (x - 1) / 2 : x / 2 - 1, ua = (x & 1) ? 3 : 1;
                int Xb = clampi(Xa + 1, Xlo, Xhi);
                Xa = clampi(Xa, Xlo, Xhi);
                for (int c = 0; c < 3; c++) v[c] = (ua * g->line[3 * Xa + c] + (4 - ua) * g->line[3 * Xb + c] + 2) >> 2;
            } else {
                vg = NULL;
            }
            uint16_t q;
            if (shape_px(&S, k, x, dy, dy2, inner, vg, row[x], &q, &whole)) row[x] = q;
        }
    }
}
