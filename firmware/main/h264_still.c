// h264_still.h. Section numbers are ITU-T H.264's.
//
// The tables in h264_still_tables.h come from OpenH264:
//   Copyright (c) 2013, Cisco Systems. All rights reserved.
//   Redistribution and use in source and binary forms, with or without modification, are permitted provided that the
//   following conditions are met: * Redistributions of source code must retain the above copyright notice, this list
//   of conditions and the following disclaimer. * Redistributions in binary form must reproduce the above copyright
//   notice, this list of conditions and the following disclaimer in the documentation and/or other materials provided
//   with the distribution.
//   THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
//   INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
//   DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
//   SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
//   SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
//   WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE
//   USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
#include "h264_still.h"
#include <string.h>
#include "h264_still_tables.h"

static const char *s_why = "";
const char *still_why(void) { return s_why; }
#define REFUSE(why) do { s_why = (why); return STILL_UNSUPPORTED; } while (0)
#define BROKEN(why) do { s_why = (why); return STILL_BROKEN; } while (0)

// ---- bits, for the headers
typedef struct { const uint8_t *p; size_t n, at; bool over; } bits_t;   // n and at in bits
static unsigned bit(bits_t *b)
{
    if (b->at >= b->n) { b->over = true; return 0; }
    unsigned v = b->p[b->at >> 3] >> (7 - (b->at & 7)) & 1;
    b->at++;
    return v;
}
static unsigned bitsn(bits_t *b, int k) { unsigned v = 0; while (k-- > 0) v = v << 1 | bit(b); return v; }
static unsigned ue(bits_t *b)
{
    int z = 0;
    while (!bit(b)) if (b->over || ++z > 31) { b->over = true; return 0; }
    return (1u << z) - 1 + bitsn(b, z);
}
static int se(bits_t *b) { unsigned v = ue(b); return v & 1 ? (int)(v / 2 + 1) : -(int)(v / 2); }

typedef struct { bool there; uint8_t w4[3][16], w8[64]; } lists_t;   // the scaling lists an I picture uses, by place
typedef struct {
    int id, mbw, mbh, crop_l, crop_r, crop_t, crop_b;   // crops in pixels
    int frame_num_bits, poc_type, poc_bits;
    bool delta_zero;
    lists_t q;
} sps_t;
typedef struct { int id, sps, qp, cqp[2]; bool poc_present, deblock, redundant, t8; lists_t q; } pps_t;

static const uint8_t ZIG[16] = { 0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15 };   // row * 4 + column

// 7.3.2.1.1.1. from: the lists a missing first one falls back on, NULL: the standard's own (table 7-2, rules A and B)
static void read_lists(bits_t *b, lists_t *q, int most, const lists_t *from)
{
    q->there = true;
    for (int i = 0; i < most && !b->over; i++) {
        int n = i < 6 ? 16 : 64;
        uint8_t spare[64], *to = i < 3 ? q->w4[i] : i == 6 ? q->w8 : spare;   // the rest is for P pictures: read past
        if (!bit(b)) {
            if (i == 0) memcpy(to, from ? from->w4[0] : st_def4, 16);
            else if (i < 3) memcpy(to, q->w4[i - 1], 16);
            else if (i == 6) memcpy(to, from ? from->w8 : st_def8, 64);
            continue;
        }
        int last = 8, next = 8;
        for (int k = 0; k < n; k++) {
            if (next) next = (last + se(b)) & 255;
            if (!k && !next) { memcpy(to, n == 16 ? st_def4 : st_def8, n); break; }
            if (next) last = next;
            to[n == 16 ? ZIG[k] : st_zig8[k]] = last;
        }
    }
}

static still_err_t read_sps(bits_t *b, sps_t *s)
{
    int profile = bitsn(b, 8);
    bitsn(b, 16);
    s->id = ue(b);
    memset(&s->q, 16, sizeof(s->q));
    s->q.there = false;
    if (profile != 66 && profile != 77 && profile != 88) {
        if (profile != 100) REFUSE("profile");
        if (ue(b) != 1) REFUSE("not 4:2:0");
        if (ue(b) || ue(b)) REFUSE("more than 8 bits");
        bit(b);
        if (bit(b)) read_lists(b, &s->q, 8, NULL);
    }
    s->frame_num_bits = ue(b) + 4;
    s->poc_type = ue(b);
    s->poc_bits = 0;
    s->delta_zero = false;
    if (s->poc_type == 0) s->poc_bits = ue(b) + 4;
    else if (s->poc_type == 1) {
        s->delta_zero = bit(b);
        se(b); se(b);
        for (unsigned n = ue(b); n && !b->over; n--) se(b);
    }
    ue(b);
    bit(b);
    unsigned w = ue(b) + 1, h = ue(b) + 1;
    if (!bit(b)) REFUSE("interlaced");
    bit(b);
    s->crop_l = s->crop_r = s->crop_t = s->crop_b = 0;
    unsigned l = 0, r = 0, t = 0, d = 0;
    if (bit(b)) { l = ue(b); r = ue(b); t = ue(b); d = ue(b); }
    if (b->over || s->frame_num_bits > 16 || s->poc_bits > 16) BROKEN("sps");
    if (w > 256 || h > 256) REFUSE("too big");
    if (l + r >= w * 8 || t + d >= h * 8 || l > 2048 || r > 2048 || t > 2048 || d > 2048) BROKEN("crop");
    s->mbw = w; s->mbh = h;
    s->crop_l = 2 * l; s->crop_r = 2 * r; s->crop_t = 2 * t; s->crop_b = 2 * d;
    return STILL_OK;
}

static still_err_t read_pps(bits_t *b, pps_t *p, const sps_t *s)
{
    p->id = ue(b);
    p->sps = ue(b);
    if (!bit(b)) REFUSE("CAVLC");
    p->poc_present = bit(b);
    if (ue(b)) REFUSE("slice groups");
    ue(b); ue(b);
    bitsn(b, 3);
    p->qp = 26 + se(b);
    se(b);
    p->cqp[0] = p->cqp[1] = se(b);
    p->deblock = bit(b);
    bit(b);
    p->redundant = bit(b);
    if (b->over) BROKEN("pps");
    p->t8 = false;
    p->q = s->q;
    size_t last = b->n;   // more to read? only if something lies before the stop bit
    while (last > b->at && !(b->p[(last - 1) >> 3] >> (7 - ((last - 1) & 7)) & 1)) last--;
    if (last > b->at + 1) {
        p->t8 = bit(b);
        if (bit(b)) read_lists(b, &p->q, p->t8 ? 8 : 6, s->q.there ? &s->q : NULL);   // without the 8x8 ones: not used then
        p->cqp[1] = se(b);
        if (b->over) BROKEN("pps");
    }
    if (p->cqp[0] < -12 || p->cqp[0] > 12 || p->cqp[1] < -12 || p->cqp[1] > 12) BROKEN("chroma qp");
    return STILL_OK;
}

// ---- CABAC (9.3.3.2)
typedef struct {
    const uint8_t *p, *end;
    uint32_t range, value;   // value holds the standard's 9 bits and `extra` more, read ahead
    int extra, past;         // past: bytes made up after the end
    uint8_t ctx[ST_CTX + ST_CTX8];   // state << 1 | most probable symbol
} cabac_t;

static inline void refill(cabac_t *c)
{
    while (c->extra < 16) {
        uint32_t v = 0;
        if (c->p < c->end) v = *c->p++; else c->past++;
        c->value = c->value << 8 | v;
        c->extra += 8;
    }
}
static void cabac_start(cabac_t *c, const uint8_t *p, const uint8_t *end)
{
    c->p = p; c->end = end;
    c->range = 510;
    c->value = 0;
    c->extra = -9;
    c->past = 0;
    refill(c);
}
static void cabac_contexts(cabac_t *c, int qp)
{
    for (int i = 0; i < ST_CTX + ST_CTX8; i++) {
        int s = ((st_ctx_mn[i][0] * qp) >> 4) + st_ctx_mn[i][1];
        s = s < 1 ? 1 : s > 126 ? 126 : s;
        c->ctx[i] = s <= 63 ? (63 - s) << 1 : (s - 64) << 1 | 1;
    }
}
static inline int bin(cabac_t *c, uint8_t *ctx)
{
    unsigned s = *ctx, st = s >> 1, b = s & 1;
    uint32_t lps = st_lps[st][c->range >> 6 & 3];
    c->range -= lps;
    uint32_t t = c->range << c->extra;
    if (c->value < t) {
        if (st < 62) *ctx = s + 2;
        if (c->range >= 256) return b;
        c->range <<= 1;
        c->extra--;
    } else {
        c->value -= t;
        int n = __builtin_clz(lps) - 23;
        c->range = lps << n;
        c->extra -= n;
        *ctx = st_next_lps[st] << 1 | (st ? b : b ^ 1);
        b ^= 1;
    }
    if (c->extra < 8) refill(c);
    return b;
}
static inline int bypass(cabac_t *c)
{
    c->extra--;
    uint32_t t = c->range << c->extra;
    int b = c->value >= t;
    if (b) c->value -= t;
    if (c->extra < 8) refill(c);
    return b;
}
static int terminate(cabac_t *c)
{
    c->range -= 2;
    uint32_t t = c->range << c->extra;
    if (c->value >= t) return 1;
    if (c->range < 256) { c->range <<= 1; c->extra--; }
    if (c->extra < 8) refill(c);
    return 0;
}

// ---- one block of 16x16 and its neighbours
enum { MB_NONE, MB_I4, MB_I16, MB_PCM };
typedef struct {
    uint8_t type, cbp, cmode, t8;   // cbp: luma 0-3, chroma 4-5. t8: its luma is in 8x8 pieces
    uint8_t mode[4];            // the 4x4 prediction modes along the edge it shares
    uint8_t nz[8];              // coded blocks along that edge: 4 luma, 2 Cb, 2 Cr
    uint8_t dc;                 // coded DC: bit 0 luma, 1 Cb, 2 Cr
} edge_t;

#define YS 32
#define CS 16
typedef struct {
    cabac_t c;
    edge_t left, *top;          // top: one a column
    uint8_t *line[3];           // the last pixel row of the blocks above: Y, Cb, Cr
    uint8_t *strip[3];          // this row of blocks, 16 (8) lines
    uint8_t y[17 * YS], u[2][9 * CS];   // this block, with the pixels above (row 0) and left (column 0) of it
    int16_t k[16];              // coefficients of one 4x4
    int32_t k8[64];             // and of one 8x8
    const lists_t *q;
    bool t8;                    // blocks may pick the 8x8 transform
    int mbw, first, qp, last_dqp;
    int cqp[2];
    bool a, b, cc, d;           // left, above, above right, above left are there to lean on
} dec_t;

static const uint8_t BX[16] = { 0, 1, 0, 1, 2, 3, 2, 3, 0, 1, 0, 1, 2, 3, 2, 3 };
static const uint8_t BY[16] = { 0, 0, 1, 1, 0, 0, 1, 1, 2, 2, 3, 3, 2, 2, 3, 3 };
static const uint8_t NORM[6][3] = { { 10, 16, 13 }, { 11, 18, 14 }, { 13, 20, 16 }, { 14, 23, 18 }, { 16, 25, 20 }, { 18, 29, 23 } };
static const uint8_t NPOS[16] = { 0, 2, 0, 2, 2, 1, 2, 1, 0, 2, 0, 2, 2, 1, 2, 1 };
static const uint8_t QPC[22] = { 29, 30, 31, 32, 32, 33, 34, 34, 35, 35, 36, 36, 37, 37, 37, 38, 38, 38, 39, 39, 39, 39 };

static inline uint8_t clip(int v) { return v & ~255 ? (v < 0 ? 0 : 255) : v; }

// Coefficients of one block (7.3.5.3.3), in scan order into lv[from..]. Returns how many aren't zero.
static int residual(cabac_t *c, int cat, int most, int16_t *lv)
{
    static const uint8_t MAP[5] = { 0, 15, 29, 44, 47 }, ABS[5] = { 0, 10, 20, 30, 39 };
    uint8_t *sig, *last, *lev;
    if (cat == 5) { sig = c->ctx + ST_CTX + 3; last = sig + 15; lev = sig + 24; }   // 402, 417, 426
    else { sig = c->ctx + 105 + MAP[cat]; last = c->ctx + 166 + MAP[cat]; lev = c->ctx + 227 + ABS[cat]; }
    uint8_t at[64];
    int n = 0, i;
    if (cat == 5) {
        for (i = 0; i < 63; i++) {
            if (!bin(c, sig + st_sig8[i])) continue;
            at[n++] = i;
            if (bin(c, last + st_last8[i])) break;
        }
    } else for (i = 0; i < most - 1; i++) {
        int k = cat == 3 && i > 2 ? 2 : i;
        if (!bin(c, sig + k)) continue;
        at[n++] = i;
        if (bin(c, last + k)) break;
    }
    if (i == most - 1) at[n++] = i;
    int ones = 0, more = 0, cap = cat == 3 ? 3 : 4;
    for (i = n - 1; i >= 0; i--) {
        int v = 1;
        if (bin(c, lev + (more ? 0 : ones < 3 ? 1 + ones : 4))) {
            uint8_t *x = lev + 5 + (more < cap ? more : cap);
            for (v = 2; v < 15 && bin(c, x); v++) {}
            if (v == 15) {
                int k = 0;
                while (bypass(c) && k < 15) { v += 1 << k; k++; }
                while (k-- > 0) v += bypass(c) << k;
            }
            more++;
        } else ones++;
        lv[at[i]] = bypass(c) ? -v : v;
    }
    return n;
}

static void add4(uint8_t *p, int stride, int16_t *k)   // 8.5.12.2, and k is zero again after
{
    for (int i = 0; i < 4; i++) {
        int16_t *r = k + 4 * i;
        int e = r[0] + r[2], f = r[0] - r[2], g = (r[1] >> 1) - r[3], h = r[1] + (r[3] >> 1);
        r[0] = e + h; r[1] = f + g; r[2] = f - g; r[3] = e - h;
    }
    for (int i = 0; i < 4; i++) {
        int e = k[i] + k[8 + i] + 32, f = k[i] - k[8 + i] + 32, g = (k[4 + i] >> 1) - k[12 + i], h = k[4 + i] + (k[12 + i] >> 1);
        uint8_t *q = p + i;
        q[0] = clip(q[0] + ((e + h) >> 6));
        q[stride] = clip(q[stride] + ((f + g) >> 6));
        q[2 * stride] = clip(q[2 * stride] + ((f - g) >> 6));
        q[3 * stride] = clip(q[3 * stride] + ((e - h) >> 6));
    }
    memset(k, 0, 16 * sizeof(*k));
}
static void scale(int16_t *k, const int16_t *lv, int from, int qp, const uint8_t *w)   // scan order -> place, times the step
{
    const uint8_t *nm = NORM[qp % 6];
    int sh = qp / 6;
    for (int i = from; i < 16; i++) if (lv[i - from]) {
        int z = ZIG[i], v = lv[i - from] * nm[NPOS[z]] * w[z];
        k[z] = sh >= 4 ? v * (1 << (sh - 4)) : (v + (1 << (3 - sh))) >> (4 - sh);
    }
}

// ---- the 8x8 transform (High profile: three of the four Nest cameras use it, 22 Dec)
static const uint8_t NORM8[6][6] = { { 20, 18, 32, 19, 25, 24 }, { 22, 19, 35, 21, 28, 26 }, { 26, 23, 42, 24, 33, 31 },
                                     { 28, 25, 45, 26, 35, 33 }, { 32, 28, 51, 30, 40, 38 }, { 36, 32, 58, 34, 46, 43 } };
static const uint8_t NPOS8[16] = { 0, 3, 4, 3, 3, 1, 5, 1, 4, 5, 2, 5, 3, 1, 5, 1 };   // by row % 4 * 4 + column % 4
static void scale8(int32_t *k, const int16_t *lv, int qp, const uint8_t *w)   // 8.5.13.1
{
    const uint8_t *nm = NORM8[qp % 6];
    int sh = qp / 6;
    for (int i = 0; i < 64; i++) if (lv[i]) {
        int z = st_zig8[i], v = lv[i] * nm[NPOS8[(z >> 3 & 3) * 4 + (z & 3)]] * w[z];
        k[z] = sh >= 6 ? v * (1 << (sh - 6)) : (v + (1 << (5 - sh))) >> (6 - sh);
    }
}
static void turn8(int32_t *r, int s)   // one row (s 1) or column (s 8) of 8.5.13.2
{
    int a = r[0] + r[4 * s], b = r[0] - r[4 * s], c = (r[2 * s] >> 1) - r[6 * s], d = r[2 * s] + (r[6 * s] >> 1);
    int e0 = a + d, e2 = b + c, e4 = b - c, e6 = a - d;
    int p = r[s], q = r[3 * s], t = r[5 * s], u = r[7 * s];
    int o1 = t - q - u - (u >> 1), o3 = p + u - q - (q >> 1), o5 = u - p + t + (t >> 1), o7 = q + t + p + (p >> 1);
    int f1 = o1 + (o7 >> 2), f7 = o7 - (o1 >> 2), f3 = o3 + (o5 >> 2), f5 = (o3 >> 2) - o5;
    r[0] = e0 + f7; r[7 * s] = e0 - f7;
    r[s] = e2 + f5; r[6 * s] = e2 - f5;
    r[2 * s] = e4 + f3; r[5 * s] = e4 - f3;
    r[3 * s] = e6 + f1; r[4 * s] = e6 - f1;
}
static void add8(uint8_t *p, int stride, int32_t *k)
{
    for (int i = 0; i < 8; i++) turn8(k + 8 * i, 1);
    for (int i = 0; i < 8; i++) turn8(k + i, 8);
    for (int y = 0; y < 8; y++, p += stride) for (int x = 0; x < 8; x++) p[x] = clip(p[x] + ((k[8 * y + x] + 32) >> 6));
    memset(k, 0, 64 * sizeof(*k));
}

static void pred4(uint8_t *p, int mode, bool a, bool b, bool c)   // 8.3.1.2
{
    int S = YS;
    uint8_t e[13];   // left bottom to top (0-3), corner (4), above and above right (5-12)
    for (int i = 0; i < 4; i++) e[i] = p[(3 - i) * S - 1];
    e[4] = p[-S - 1];
    memcpy(e + 5, p - S, 4);
    if (c) memcpy(e + 9, p - S + 4, 4); else memset(e + 9, e[8], 4);
    const uint8_t *l = e + 3, *t = e + 5;   // l[-i], t[i]
#define F3(i) ((e[(i) - 1] + 2 * e[i] + e[(i) + 1] + 2) >> 2)
#define F2(i) ((e[i] + e[(i) + 1] + 1) >> 1)
#define EACH(v) for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) p[y * S + x] = (v)
    switch (mode) {
    case 0: EACH(t[x]); break;
    case 1: EACH(l[-y]); break;
    case 2: {
        int s = 0;
        if (a) s += l[0] + l[-1] + l[-2] + l[-3];
        if (b) s += t[0] + t[1] + t[2] + t[3];
        s = a && b ? (s + 4) >> 3 : a || b ? (s + 2) >> 2 : 128;
        EACH(s);
        break;
    }
    case 3: EACH(x + y == 6 ? (t[6] + 3 * t[7] + 2) >> 2 : F3(6 + x + y)); break;
    case 4: EACH(F3(4 + x - y)); break;
    case 5: EACH(2 * x - y == -1 ? F3(4) : 2 * x - y < 0 ? F3(5 - y) : y & 1 ? F3(4 + x - (y >> 1)) : F2(4 + x - (y >> 1))); break;
    case 6: EACH(2 * y - x == -1 ? F3(4) : 2 * y - x < 0 ? F3(3 + x) : x & 1 ? F3(4 - y + (x >> 1)) : F2(3 - y + (x >> 1))); break;
    case 7: EACH(y & 1 ? F3(6 + x + (y >> 1)) : F2(5 + x + (y >> 1))); break;
    default: EACH(x + 2 * y > 5 ? l[-3] : x + 2 * y == 5 ? (l[-2] + 3 * l[-3] + 2) >> 2 :
                  x & 1 ? F3(2 - y - (x >> 1)) : F2(2 - y - (x >> 1))); break;
    }
}

static void pred8(uint8_t *p, int mode, bool a, bool b, bool c, bool dd)   // 8.3.2.2
{
    int S = YS;
    uint8_t g[25], e[25] = { 0 };   // left bottom to top (0-7), corner (8), above and above right (9-24); e is g smoothed
    for (int i = 0; i < 8; i++) g[i] = p[(7 - i) * S - 1];
    g[8] = p[-S - 1];
    memcpy(g + 9, p - S, 8);
    if (c) memcpy(g + 17, p - S + 8, 8); else memset(g + 17, g[16], 8);
#define G3(i) ((g[(i) - 1] + 2 * g[i] + g[(i) + 1] + 2) >> 2)
    if (b) {
        e[9] = dd ? G3(9) : (3 * g[9] + g[10] + 2) >> 2;
        for (int i = 10; i < 24; i++) e[i] = G3(i);
        e[24] = (g[23] + 3 * g[24] + 2) >> 2;
    }
    if (dd) e[8] = a && b ? G3(8) : a ? (3 * g[8] + g[7] + 2) >> 2 : b ? (3 * g[8] + g[9] + 2) >> 2 : g[8];
    if (a) {
        e[7] = dd ? G3(7) : (3 * g[7] + g[6] + 2) >> 2;
        for (int i = 1; i < 7; i++) e[i] = G3(i);
        e[0] = (g[1] + 3 * g[0] + 2) >> 2;
    }
    const uint8_t *l = e + 7, *t = e + 9;
#define EACH8(v) for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) p[y * S + x] = (v)
    switch (mode) {
    case 0: EACH8(t[x]); break;
    case 1: EACH8(l[-y]); break;
    case 2: {
        int s = 0;
        for (int i = 0; i < 8; i++) s += (a ? e[i] : 0) + (b ? t[i] : 0);
        s = a && b ? (s + 8) >> 4 : a || b ? (s + 4) >> 3 : 128;
        EACH8(s);
        break;
    }
    case 3: EACH8(x + y == 14 ? (t[14] + 3 * t[15] + 2) >> 2 : F3(10 + x + y)); break;
    case 4: EACH8(F3(8 + x - y)); break;
    case 5: EACH8(2 * x - y == -1 ? F3(8) : 2 * x - y < 0 ? F3(9 - y + 2 * x) : y & 1 ? F3(8 + x - (y >> 1)) : F2(8 + x - (y >> 1))); break;
    case 6: EACH8(2 * y - x == -1 ? F3(8) : 2 * y - x < 0 ? F3(7 + x - 2 * y) : x & 1 ? F3(8 - y + (x >> 1)) : F2(7 - y + (x >> 1))); break;
    case 7: EACH8(y & 1 ? F3(10 + x + (y >> 1)) : F2(9 + x + (y >> 1))); break;
    default: EACH8(x + 2 * y > 13 ? l[-7] : x + 2 * y == 13 ? (l[-6] + 3 * l[-7] + 2) >> 2 :
                   x & 1 ? F3(6 - y - (x >> 1)) : F2(6 - y - (x >> 1))); break;
    }
}

static void plane(uint8_t *p, int S, int n)   // 8.3.3.4 (n 16) and 8.3.4.4 (n 8)
{
    int H = 0, V = 0, m = n / 2;
    for (int i = 1; i <= m; i++) {
        H += i * (p[-S + m - 1 + i] - p[-S + m - 1 - i]);
        V += i * (p[(m - 1 + i) * S - 1] - p[(m - 1 - i) * S - 1]);
    }
    int a = 16 * (p[(n - 1) * S - 1] + p[-S + n - 1]);
    int b = n == 16 ? (5 * H + 32) >> 6 : (34 * H + 32) >> 6, c = n == 16 ? (5 * V + 32) >> 6 : (34 * V + 32) >> 6;
    for (int y = 0; y < n; y++) {
        int v = a + b * (1 - m) + c * (y + 1 - m) + 16;
        for (int x = 0; x < n; x++, v += b) p[y * S + x] = clip(v >> 5);
    }
}
static void copy_up(uint8_t *p, int S, int n) { for (int y = 0; y < n; y++) memcpy(p + y * S, p - S, n); }
static void copy_left(uint8_t *p, int S, int n) { for (int y = 0; y < n; y++) memset(p + y * S, p[y * S - 1], n); }

static void pred16(dec_t *d, int mode)
{
    uint8_t *p = d->y + YS + 1;
    if (mode == 0) copy_up(p, YS, 16);
    else if (mode == 1) copy_left(p, YS, 16);
    else if (mode == 3) plane(p, YS, 16);
    else {
        int s = 0;
        for (int i = 0; i < 16; i++) s += (d->a ? p[i * YS - 1] : 0) + (d->b ? p[i - YS] : 0);
        s = d->a && d->b ? (s + 16) >> 5 : d->a || d->b ? (s + 8) >> 4 : 128;
        for (int y = 0; y < 16; y++) memset(p + y * YS, s, 16);
    }
}
static void predc(dec_t *d, uint8_t *p, int mode)
{
    if (mode == 1) copy_left(p, CS, 8);
    else if (mode == 2) copy_up(p, CS, 8);
    else if (mode == 3) plane(p, CS, 8);
    else for (int by = 0; by < 2; by++) for (int bx = 0; bx < 2; bx++) {
        int l = 0, t = 0, v;
        uint8_t *q = p + by * 4 * CS + bx * 4;
        for (int i = 0; i < 4; i++) { l += p[(by * 4 + i) * CS - 1]; t += p[bx * 4 + i - CS]; }
        bool a = d->a, b = d->b;
        if (bx != by && a && b) { if (bx) a = false; else b = false; }   // the corners off the diagonal lean on one side
        v = a && b ? (l + t + 4) >> 3 : a ? (l + 2) >> 2 : b ? (t + 2) >> 2 : 128;
        for (int y = 0; y < 4; y++) memset(q + y * CS, v, 4);
    }
}

// Is it coded? (9.3.3.1.1.9: a neighbour that isn't there counts as coded, one with nothing in it as not)
static int coded(dec_t *d, int cat, int a, int b) { return bin(&d->c, d->c.ctx + 85 + 4 * cat + a + 2 * b); }

static still_err_t block(dec_t *d, int mx, int addr)
{
    cabac_t *c = &d->c;
    edge_t *L = &d->left, *T = &d->top[mx], now = { 0 };
    d->a = mx > 0 && addr - 1 >= d->first;
    d->b = addr - d->mbw >= d->first;
    d->cc = mx < d->mbw - 1 && addr - d->mbw + 1 >= d->first;
    d->d = mx > 0 && addr - d->mbw - 1 >= d->first;
    const bool a = d->a, b = d->b;

    // the pixels around it. Row 0, column 0 (the corner) was kept from the block before: line[] moved on since
    uint8_t *Y = d->y;
    Y[0] = Y[16];
    for (int i = 1; i < 17; i++) Y[i * YS] = Y[i * YS + 16];
    memcpy(Y + 1, d->line[0] + mx * 16, 16);
    if (d->cc) memcpy(Y + 17, d->line[0] + mx * 16 + 16, 8);
    for (int p = 0; p < 2; p++) {
        uint8_t *U = d->u[p];
        U[0] = U[8];
        for (int i = 1; i < 9; i++) U[i * CS] = U[i * CS + 8];
        memcpy(U + 1, d->line[1 + p] + mx * 8, 8);
    }

    uint8_t nzl[4][4] = { 0 }, nzc[2][2][2] = { 0 }, mode[4][4];
    int16_t lv[64];
    int type;   // 0: 4x4, 1-24: 16x16, 25: raw
    if (!bin(c, c->ctx + 3 + (a && L->type != MB_I4) + (b && T->type != MB_I4))) type = 0;
    else if (terminate(c)) type = 25;
    else {
        type = 1 + 12 * bin(c, c->ctx + 6);
        if (bin(c, c->ctx + 7)) type += 4 + 4 * bin(c, c->ctx + 8);
        type += 2 * bin(c, c->ctx + 9);
        type += bin(c, c->ctx + 10);
    }

    if (type == 25) {
        // 9.3.1.2: the bits start at the next whole byte after what CABAC has used
        c->extra -= 7;
        const uint8_t *p = c->p - (c->extra >> 3);
        if (c->past || c->end - p < 384) BROKEN("raw block");
        for (int y = 1; y < 17; y++, p += 16) memcpy(Y + y * YS + 1, p, 16);
        for (int k = 0; k < 2; k++) for (int y = 1; y < 9; y++, p += 8) memcpy(d->u[k] + y * CS + 1, p, 8);
        cabac_start(c, p, c->end);
        now.type = MB_PCM;
        now.cbp = 0x2f;
        now.dc = 7;
        memset(now.nz, 1, 8);
        memset(now.mode, 2, 4);
        d->last_dqp = 0;
        *L = *T = now;
        goto out;
    }

    int imode = 0;
    memset(mode, 2, sizeof(mode));
    if (!type) {
        now.type = MB_I4;
        now.t8 = d->t8 && bin(c, c->ctx + ST_CTX + (a && L->t8) + (b && T->t8));
        for (int i = 0; i < 16; i += now.t8 ? 4 : 1) {   // an 8x8 piece leans on the same two 4x4 neighbours (8.3.2.1)
            int x = BX[i], y = BY[i];
            int ma = x ? mode[y][x - 1] : a ? L->mode[y] : -1, mb = y ? mode[y - 1][x] : b ? T->mode[x] : -1;
            int m = ma < 0 || mb < 0 ? 2 : ma < mb ? ma : mb;
            if (!bin(c, c->ctx + 68)) {
                int r = bin(c, c->ctx + 69);
                r |= bin(c, c->ctx + 69) << 1;
                r |= bin(c, c->ctx + 69) << 2;
                m = r < m ? r : r + 1;
            }
            mode[y][x] = m;
            if (now.t8) mode[y][x + 1] = mode[y + 1][x] = mode[y + 1][x + 1] = m;
        }
    } else {
        now.type = MB_I16;
        imode = (type - 1) & 3;
        now.cbp = ((type - 1) / 4 % 3) << 4 | (type > 12 ? 15 : 0);
    }

    if (bin(c, c->ctx + 64 + (a && L->cmode) + (b && T->cmode)))
        now.cmode = !bin(c, c->ctx + 67) ? 1 : !bin(c, c->ctx + 67) ? 2 : 3;
    // what a prediction leans on must be there
    if ((now.cmode == 1 && !a) || (now.cmode == 2 && !b) || (now.cmode == 3 && !(a && b && d->d))) BROKEN("chroma mode");
    if (type && ((imode == 0 && !b) || (imode == 1 && !a) || (imode == 3 && !(a && b && d->d)))) BROKEN("16x16 mode");

    if (!type) {
        int cbp = 0;
        for (int i = 0; i < 4; i++) {
            int za = i & 1 ? !(cbp & 1 << (i - 1)) : a && !(L->cbp & 2 << (i & 2));
            int zb = i & 2 ? !(cbp & 1 << (i - 2)) : b && !(T->cbp & 4 << (i & 1));
            cbp |= bin(c, c->ctx + 73 + za + 2 * zb) << i;
        }
        int ca = a ? L->cbp >> 4 : 0, cb = b ? T->cbp >> 4 : 0;
        if (bin(c, c->ctx + 77 + !!ca + 2 * !!cb)) cbp |= 16 << bin(c, c->ctx + 81 + (ca == 2) + 2 * (cb == 2));
        now.cbp = cbp;
    }

    int dqp = 0;
    if (type || now.cbp) {
        if (bin(c, c->ctx + 60 + (d->last_dqp != 0))) {
            int k = 1;
            if (bin(c, c->ctx + 62)) for (k = 2; k < 104 && bin(c, c->ctx + 63); k++) {}
            dqp = k & 1 ? (k + 1) / 2 : -(k / 2);
        }
        if (dqp < -26 || dqp > 26) BROKEN("qp");
        d->qp = (d->qp + dqp + 52) % 52;
    }
    d->last_dqp = dqp;

    // luma
    uint8_t *P = Y + YS + 1;
    int16_t dc[16] = { 0 };
    if (type) {
        pred16(d, imode);
        int ndc = 0;
        if (coded(d, 0, a ? L->dc & 1 : 1, b ? T->dc & 1 : 1)) {
            now.dc |= 1;
            memset(lv, 0, sizeof(lv));
            ndc = residual(c, 0, 16, lv);
        }
        if (ndc) {   // 8.5.10
            int m[16], step = NORM[d->qp % 6][0] * d->q->w4[0][0], sh = d->qp / 6;
            for (int i = 0; i < 16; i++) m[ZIG[i]] = lv[i];
            for (int i = 0; i < 4; i++) {
                int *r = m + 4 * i, e = r[0] + r[1], f = r[0] - r[1], g = r[2] + r[3], h = r[2] - r[3];
                r[0] = e + g; r[1] = e - g; r[2] = f - h; r[3] = f + h;
            }
            for (int i = 0; i < 4; i++) {
                int e = m[i] + m[4 + i], f = m[i] - m[4 + i], g = m[8 + i] + m[12 + i], h = m[8 + i] - m[12 + i];
                m[i] = e + g; m[4 + i] = e - g; m[8 + i] = f - h; m[12 + i] = f + h;
            }
            for (int i = 0; i < 16; i++) dc[i] = sh >= 6 ? (m[i] * step) * (1 << (sh - 6)) : (m[i] * step + (1 << (5 - sh))) >> (6 - sh);
        }
    }
    if (now.t8) for (int i = 0; i < 4; i++) {
        int x = 2 * (i & 1), y = i & 2, m = mode[y][x];
        uint8_t *q = P + y * 4 * YS + x * 4;
        bool ha = x || a, hb = y || b, hc = y ? !x : x ? d->cc : b, corner = x ? (y || b) : y ? a : d->d;
        if (((m == 0 || m == 3 || m == 7) && !hb) || ((m == 1 || m == 8) && !ha) || (m >= 4 && m <= 6 && !(ha && hb && corner)))
            BROKEN("8x8 mode");
        pred8(q, m, ha, hb, hc, corner);
        if (!(now.cbp & 1 << i)) continue;
        memset(lv, 0, sizeof(lv));
        residual(c, 5, 64, lv);
        scale8(d->k8, lv, d->qp, d->q->w8);
        add8(q, YS, d->k8);
        nzl[y][x] = nzl[y][x + 1] = nzl[y + 1][x] = nzl[y + 1][x + 1] = 1;
    }
    else for (int i = 0; i < 16; i++) {
        int x = BX[i], y = BY[i];
        uint8_t *q = P + y * 4 * YS + x * 4;
        bool any = false;
        if (!type) {
            bool ha = x || a, hb = y || b, hc = y ? !(i == 3 || i == 7 || i == 11 || i == 13 || i == 15) : x < 3 ? b : d->cc;
            int m = mode[y][x];
            bool corner = x ? (y || b) : y ? a : d->d;
            if (((m == 0 || m == 3 || m == 7) && !hb) || ((m == 1 || m == 8) && !ha) || (m >= 4 && m <= 6 && !(ha && hb && corner)))
                BROKEN("4x4 mode");
            pred4(q, m, ha, hb, hc);
        }
        if (now.cbp & 1 << (i >> 2)) {
            int na = x ? nzl[y][x - 1] : a ? L->nz[y] : 1, nb = y ? nzl[y - 1][x] : b ? T->nz[x] : 1;
            if (coded(d, type ? 1 : 2, na, nb)) {
                nzl[y][x] = 1;
                memset(lv, 0, sizeof(lv));
                residual(c, type ? 1 : 2, type ? 15 : 16, lv);
                scale(d->k, lv, type ? 1 : 0, d->qp, d->q->w4[0]);
                any = true;
            }
        }
        if (type && dc[y * 4 + x]) { d->k[0] = dc[y * 4 + x]; any = true; }
        if (any) add4(q, YS, d->k);
    }

    // chroma
    int16_t cdc[2][4] = { 0 };
    predc(d, d->u[0] + CS + 1, now.cmode);
    predc(d, d->u[1] + CS + 1, now.cmode);
    int cq[2];
    for (int p = 0; p < 2; p++) {
        int q = d->qp + d->cqp[p];
        q = q < 0 ? 0 : q > 51 ? 51 : q;
        cq[p] = q < 30 ? q : QPC[q - 30];
    }
    if (now.cbp >> 4) for (int p = 0; p < 2; p++) {
        if (!coded(d, 3, a ? L->dc >> (1 + p) & 1 : 1, b ? T->dc >> (1 + p) & 1 : 1)) continue;
        now.dc |= 2 << p;
        memset(lv, 0, sizeof(lv));
        residual(c, 3, 4, lv);
        int e = lv[0] + lv[1], f = lv[0] - lv[1], g = lv[2] + lv[3], h = lv[2] - lv[3], step = NORM[cq[p] % 6][0] * d->q->w4[1 + p][0], sh = cq[p] / 6;
        int m[4] = { e + g, f + h, e - g, f - h };
        for (int i = 0; i < 4; i++) cdc[p][i] = ((m[i] * step) * (1 << sh)) >> 5;   // 8.5.11.2
    }
    for (int p = 0; p < 2; p++) for (int i = 0; i < 4; i++) {
        int x = i & 1, y = i >> 1;
        bool any = false;
        if (now.cbp & 0x20) {
            int na = x ? nzc[p][y][0] : a ? L->nz[4 + 2 * p + y] : 1, nb = y ? nzc[p][0][x] : b ? T->nz[4 + 2 * p + x] : 1;
            if (coded(d, 4, na, nb)) {
                nzc[p][y][x] = 1;
                memset(lv, 0, sizeof(lv));
                residual(c, 4, 15, lv);
                scale(d->k, lv, 1, cq[p], d->q->w4[1 + p]);
                any = true;
            }
        }
        if (cdc[p][i]) { d->k[0] = cdc[p][i]; any = true; }
        if (any) add4(d->u[p] + (1 + 4 * y) * CS + 1 + 4 * x, CS, d->k);
    }

    *L = *T = now;
    for (int i = 0; i < 4; i++) {
        L->mode[i] = mode[i][3]; T->mode[i] = mode[3][i];
        L->nz[i] = nzl[i][3]; T->nz[i] = nzl[3][i];
    }
    for (int p = 0; p < 2; p++) for (int i = 0; i < 2; i++) {
        L->nz[4 + 2 * p + i] = nzc[p][i][1];
        T->nz[4 + 2 * p + i] = nzc[p][1][i];
    }
out:
    if (c->past > 4) BROKEN("ends early");
    for (int i = 0; i < 16; i++) memcpy(d->strip[0] + (i * d->mbw + mx) * 16, Y + (i + 1) * YS + 1, 16);
    memcpy(d->line[0] + mx * 16, Y + 16 * YS + 1, 16);
    for (int p = 0; p < 2; p++) {
        for (int i = 0; i < 8; i++) memcpy(d->strip[1 + p] + (i * d->mbw + mx) * 8, d->u[p] + (i + 1) * CS + 1, 8);
        memcpy(d->line[1 + p] + mx * 8, d->u[p] + 8 * CS + 1, 8);
    }
    return STILL_OK;
}

// ---- making it small: each small pixel is the average of by x by
typedef struct { uint8_t *out; uint16_t *sum; int w, h, by, x0, y0, stride, line, row; uint32_t inv; } shrink_t;
static void shrink(shrink_t *s, const uint8_t *px, int lines)
{
    for (int l = 0; l < lines; l++, s->line++, px += s->stride) {
        if (s->line < s->y0 || s->row >= s->h) continue;
        const uint8_t *q = px + s->x0;
        for (int x = 0; x < s->w; x++) {
            unsigned v = 0;
            for (int i = 0; i < s->by; i++) v += *q++;
            s->sum[x] += v;
        }
        if ((s->line - s->y0) % s->by != s->by - 1) continue;
        uint8_t *o = s->out + s->row++ * s->w;
        for (int x = 0; x < s->w; x++) o[x] = (s->sum[x] * s->inv + 32768) >> 16;
        memset(s->sum, 0, s->w * sizeof(*s->sum));
    }
}

// ---- the pieces of an access unit
static const uint8_t *next_code(const uint8_t *p, const uint8_t *end)   // at 00 00 01, or end
{
    for (; p + 3 <= end; p++) {
        if (p[2] > 1) { p += 2; continue; }
        if (!p[0] && !p[1] && p[2] == 1) return p;
    }
    return end;
}
bool h264_still_is_key(const uint8_t *au, size_t len)
{
    const uint8_t *end = au + len, *p = next_code(au, end);
    unsigned got = 0;
    for (; p + 3 < end; p = next_code(p + 3, end)) {
        int t = p[3] & 31;
        if (t == 7) got |= 1; else if (t == 8) got |= 2; else if (t == 5) return got == 3;
    }
    return false;
}
static size_t unescape(uint8_t *p, size_t n)
{
    size_t o = 0;
    int z = 0;
    for (size_t i = 0; i < n; i++) {
        if (z >= 2 && p[i] == 3) { z = 0; continue; }
        z = p[i] ? 0 : z + 1;
        p[o++] = p[i];
    }
    return o;
}

static still_err_t slice(dec_t *d, const sps_t *s, const pps_t *p, int nal, uint8_t *data, size_t n, int *next,
                         shrink_t sh[3], const still_cfg_t *cfg)
{
    bits_t b = { data, n * 8, 0, false };
    d->first = ue(&b);
    unsigned t = ue(&b);
    if (t % 5 != 2) REFUSE("a keyframe slice that isn't I");
    if ((int)ue(&b) != p->id) REFUSE("another PPS");
    if (d->first != *next) BROKEN("a slice is missing");
    bitsn(&b, s->frame_num_bits);
    ue(&b);
    if (s->poc_type == 0) { bitsn(&b, s->poc_bits); if (p->poc_present) se(&b); }
    else if (s->poc_type == 1 && !s->delta_zero) { se(&b); if (p->poc_present) se(&b); }
    if (p->redundant && ue(&b)) return STILL_OK;   // a spare copy
    if (nal >> 5 & 3) bitsn(&b, 2);
    d->qp = p->qp + se(&b);
    if (p->deblock && ue(&b) != 1) { se(&b); se(&b); }
    if (b.over || d->qp < 0 || d->qp > 51) BROKEN("slice header");
    d->cqp[0] = p->cqp[0]; d->cqp[1] = p->cqp[1];
    d->last_dqp = 0;
    d->q = &p->q;
    d->t8 = p->t8;
    cabac_contexts(&d->c, d->qp);
    cabac_start(&d->c, data + (b.at + 7) / 8, data + n);
    int most = s->mbw * s->mbh;
    for (int at = d->first; ; ) {
        if (at >= most) BROKEN("too many blocks");
        still_err_t e = block(d, at % s->mbw, at);
        if (e != STILL_OK) return e;
        at++;
        if (at % s->mbw == 0) {
            for (int i = 0; i < 3; i++) shrink(&sh[i], d->strip[i], i ? 8 : 16);
            if (cfg->row && !cfg->row(cfg->ctx)) return STILL_STOPPED;
        }
        *next = at;
        if (terminate(&d->c)) return STILL_OK;
    }
}

still_err_t h264_still(uint8_t *au, size_t len, const still_cfg_t *cfg, still_pic_t *out)
{
    s_why = "";
    *out = (still_pic_t){ 0 };
    uint8_t *end = au + len, *p = (uint8_t *)next_code(au, end);
    sps_t s = { .id = -1 };
    pps_t pp = { .id = -1 };
    dec_t *d = NULL;
    uint8_t *mem = NULL;
    shrink_t sh[3];
    int next = 0;
    still_err_t e = STILL_NO_KEYFRAME;
    while (p + 4 <= end) {
        uint8_t *q = (uint8_t *)next_code(p + 3, end);
        int nal = p[3], kind = nal & 31;
        if (kind == 7 || kind == 8 || kind == 5) {
            uint8_t *data = p + 4;
            size_t n = unescape(data, q - data);
            bits_t b = { data, n * 8, 0, false };
            if (kind == 7 && !d) { if ((e = read_sps(&b, &s)) != STILL_OK) goto done; e = STILL_NO_KEYFRAME; }
            else if (kind == 8 && !d && s.id >= 0) { if ((e = read_pps(&b, &pp, &s)) != STILL_OK) goto done; e = STILL_NO_KEYFRAME; }
            else if (kind == 5) {
                if (s.id < 0 || pp.id < 0 || pp.sps != s.id) { e = STILL_NO_KEYFRAME; goto done; }
                if (!d) {
                    int w = s.mbw * 16 - s.crop_l - s.crop_r, h = s.mbh * 16 - s.crop_t - s.crop_b, by = 1;
                    while (w / by > cfg->max_w && by < 16) by++;
                    out->w = w / by & ~1;
                    out->h = h / by & ~1;
                    if (out->w < 2 || out->h < 2) { s_why = "too small"; e = STILL_UNSUPPORTED; goto done; }
                    int W = s.mbw * 16;
                    size_t sums = 2 * out->w * sizeof(uint16_t), tops = s.mbw * sizeof(edge_t);
                    d = cfg->alloc(sizeof(*d));
                    mem = cfg->alloc(sums + tops + W * 2 + W * 24);
                    out->i420 = cfg->alloc(out->w * out->h * 3 / 2);
                    if (!d || !mem || !out->i420) { e = STILL_NO_MEMORY; goto done; }
                    memset(d, 0, sizeof(*d));
                    memset(mem, 0, sums + tops + W * 2);
                    d->mbw = s.mbw;
                    uint16_t *sum = (uint16_t *)mem;
                    uint8_t *m = mem + sums;
                    d->top = (edge_t *)m; m += tops;
                    d->line[0] = m; d->line[1] = m + W; d->line[2] = m + W + W / 2; m += 2 * W;
                    d->strip[0] = m; d->strip[1] = m + 16 * W; d->strip[2] = m + 20 * W;
                    uint8_t *o = out->i420;
                    for (int i = 0; i < 3; i++) {
                        int c = i ? 2 : 1;
                        sh[i] = (shrink_t){ .out = o, .sum = sum, .w = out->w / c, .h = out->h / c, .by = by, .x0 = s.crop_l / c,
                                            .y0 = s.crop_t / c, .stride = W / c, .inv = 65536u / (by * by) };
                        o += sh[i].w * sh[i].h;
                        sum += sh[i].w;
                    }
                }
                if ((e = slice(d, &s, &pp, nal, data, n, &next, sh, cfg)) != STILL_OK) goto done;
            }
        }
        p = q;
    }
    if (d && next != s.mbw * s.mbh) { s_why = "blocks missing"; e = STILL_BROKEN; }
done:
    if (d) cfg->release(d);
    if (mem) cfg->release(mem);
    if (e != STILL_OK) {
        if (out->i420) cfg->release(out->i420);
        *out = (still_pic_t){ 0 };
    }
    return e;
}
