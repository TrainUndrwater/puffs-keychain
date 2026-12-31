// clip8_logic.c: see clip8_logic.h
#include "clip8_logic.h"
#include <string.h>

void clip8_palette(const uint8_t *c, uint16_t *pal)
{
    for (int i = 0; i < 256; i++, c += 3) pal[i] = (uint16_t)(((c[0] & 0xF8) << 8) | ((c[1] & 0xFC) << 3) | (c[2] >> 3));
}

void clip8_begin(clip8_t *c, uint16_t *out, int side)
{
    c->out = out;
    c->side = side;
    c->at = 0;
    c->sy = c->oy = 0;
}

// RGB565 with room between its colours, so one multiply mixes all three (w of 32)
static inline uint32_t wide(uint16_t v) { return (v | (uint32_t)v << 16) & 0x07E0F81F; }
static inline uint32_t mix(uint32_t a, uint32_t b, uint32_t w) { return ((a * (32 - w) + b * w) >> 5) & 0x07E0F81F; }
static inline uint16_t narrow(uint32_t v) { return (uint16_t)(v | v >> 16); }
// where the k-th of the smaller picture's pixels sits among the source's, in 1/65536 px (the middle of each on the
// middle of its share); step: the source pixels to one of its own
static inline int32_t place(int k, int32_t step)
{
    int32_t p = k * step + step / 2 - 32768;
    return p < 0 ? 0 : p > (CLIP8_SIDE - 1) * 65536 ? (CLIP8_SIDE - 1) * 65536 : p;
}

static void source_row(clip8_t *c)   // c->line is whole: made to the width, and the rows now between two source rows made
{
    int side = c->side, y = c->sy++;
    int32_t step = CLIP8_SIDE * 65536 / side;
    uint32_t *now = c->row[y & 1], *was = c->row[(y - 1) & 1];
    for (int x = 0; x < side; x++) {
        int32_t p = place(x, step);
        int i = p >> 16;
        now[x] = mix(wide(c->pal[c->line[i]]), wide(c->pal[c->line[i + 1 < CLIP8_SIDE ? i + 1 : i]]), (uint32_t)(p & 0xFFFF) >> 11);
    }
    for (; c->oy < side; c->oy++) {
        int32_t p = place(c->oy, step);
        int i = p >> 16;
        uint32_t w = (uint32_t)(p & 0xFFFF) >> 11;
        if (i + (w ? 1 : 0) > y) return;   // its lower row is still to come
        uint16_t *o = c->out + (size_t)c->oy * side;
        if (i == y) for (int x = 0; x < side; x++) o[x] = narrow(now[x]);
        else for (int x = 0; x < side; x++) o[x] = narrow(mix(was[x], now[x], w));
    }
}

bool clip8_feed(clip8_t *c, const uint8_t *p, size_t n)
{
    if (n > CLIP8_BYTES - c->at) return false;
    if (c->at < CLIP8_PAL) {
        size_t k = CLIP8_PAL - c->at < n ? CLIP8_PAL - c->at : n;
        memcpy((uint8_t *)c->pal + c->at, p, k);
        c->at += k;
        p += k;
        n -= k;
    }
    if (c->side == CLIP8_SIDE) {   // its own size: straight in
        uint16_t *o = c->out + (c->at - CLIP8_PAL);
        const uint16_t *pal = c->pal;
        c->at += n;
        for (; n >= 4; n -= 4, p += 4, o += 4) { o[0] = pal[p[0]]; o[1] = pal[p[1]]; o[2] = pal[p[2]]; o[3] = pal[p[3]]; }
        while (n--) *o++ = pal[*p++];
        return true;
    }
    while (n) {
        size_t x = (c->at - CLIP8_PAL) % CLIP8_SIDE, k = CLIP8_SIDE - x < n ? CLIP8_SIDE - x : n;
        memcpy(c->line + x, p, k);
        c->at += k;
        p += k;
        n -= k;
        if (x + k == CLIP8_SIDE) source_row(c);
    }
    return true;
}
bool clip8_whole(const clip8_t *c) { return c->at == CLIP8_BYTES && (c->side == CLIP8_SIDE || c->oy == c->side); }
