#include "png_rows.h"
#include <stdlib.h>
#include <string.h>

static uint32_t be(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
bool png_open(png_t *p, const uint8_t *png, size_t n, int w, int h)
{
    static const uint8_t SIG[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    *p = (png_t){ .png = png, .n = n, .w = w, .h = h };
    if (n < 45 || memcmp(png, SIG, 8) || be(png + 8) != 13 || memcmp(png + 12, "IHDR", 4)) return false;
    const uint8_t *i = png + 16;
    p->depth = i[8];
    p->type = i[9];
    if (be(i) != (uint32_t)w || be(i + 4) != (uint32_t)h || i[10] || i[11] || i[12]) return false;
    static const uint8_t CH[7] = { 1, 0, 3, 1, 2, 0, 4 };
    if (p->type > 6 || !CH[p->type] || (p->depth != 8 && !((p->type == 3 || p->type == 0) && (p->depth == 1 || p->depth == 2 || p->depth == 4)))) return false;
    const int bits = CH[p->type] * p->depth;
    p->bpp = bits < 8 ? 1 : bits / 8;
    p->stride = 1 + (w * bits + 7) / 8;
    for (int c = 0; c < 256; c++) p->pal[c][3] = 255;
    for (p->at = 33; p->at + 12 <= n;) {
        const uint32_t len = be(png + p->at);
        const uint8_t *t = png + p->at + 4, *d = t + 4;
        if (len > n - p->at - 12) return false;
        if (!memcmp(t, "IDAT", 4)) return p->type != 3 || p->npal > 0;
        if (!memcmp(t, "PLTE", 4)) {
            p->npal = (int)(len / 3);
            if (p->npal > 256) return false;
            for (int c = 0; c < p->npal; c++) memcpy(p->pal[c], d + 3 * c, 3);
        }
        if (!memcmp(t, "tRNS", 4) && p->type == 3) for (uint32_t c = 0; c < len && c < 256; c++) p->pal[c][3] = d[c];
        p->at += len + 12;
    }
    return false;
}
bool png_next(png_t *p, const uint8_t **in, size_t *len)
{
    while (p->at + 12 <= p->n) {
        const uint32_t k = be(p->png + p->at);
        if (k > p->n - p->at - 12 || memcmp(p->png + p->at + 4, "IDAT", 4)) return false;
        *in = p->png + p->at + 8;
        *len = k;
        p->at += k + 12;
        if (k) return true;
    }
    return false;
}
static uint16_t rgb(const uint8_t *c, int a)   // on white
{
    const int r = (c[0] * a + 255 * (255 - a) + 127) / 255, g = (c[1] * a + 255 * (255 - a) + 127) / 255, b = (c[2] * a + 255 * (255 - a) + 127) / 255;
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
}
static void row_done(png_t *p)
{
    uint8_t *c = p->cur + 1;
    const uint8_t *u = p->prev + 1;
    const int n = p->stride - 1, b = p->bpp, f = p->cur[0];
    if (f > 4) { p->bad = true; return; }
    for (int i = 0; f && i < n; i++) {
        const int l = i >= b ? c[i - b] : 0, up = u[i], ul = i >= b ? u[i - b] : 0;
        int v = f == 1 ? l : f == 2 ? up : (l + up) / 2;
        if (f == 4) {
            const int e = l + up - ul, da = abs(e - l), db = abs(e - up), dc = abs(e - ul);
            v = da <= db && da <= dc ? l : db <= dc ? up : ul;
        }
        c[i] = (uint8_t)(c[i] + v);
    }
    for (int x = 0; x < p->w; x++) {
        if (p->type == 3 || (p->type == 0 && p->depth < 8)) {
            const int d = p->depth, k = c[x * d / 8] >> (8 - d - x * d % 8) & ((1 << d) - 1);
            const uint8_t g = (uint8_t)(k * 255 / ((1 << d) - 1)), one[3] = { g, g, g };
            p->out[x] = p->type == 3 ? rgb(p->pal[k], p->pal[k][3]) : rgb(one, 255);
        } else {
            const uint8_t *q = c + x * b, one[3] = { q[0], q[0], q[0] };
            p->out[x] = p->type == 0 ? rgb(one, 255) : p->type == 4 ? rgb(one, q[1]) : rgb(q, p->type == 6 ? q[3] : 255);
        }
    }
    p->row(p->ctx, p->y++, p->out);
    uint8_t *t = p->prev;
    p->prev = p->cur;
    p->cur = t;
    p->k = 0;
}
void png_take(png_t *p, const uint8_t *raw, size_t n)
{
    while (n && !p->bad && p->y < p->h) {
        size_t k = (size_t)(p->stride - p->k);
        if (k > n) k = n;
        memcpy(p->cur + p->k, raw, k);
        p->k += (int)k;
        raw += k;
        n -= k;
        if (p->k == p->stride) row_done(p);
    }
}
