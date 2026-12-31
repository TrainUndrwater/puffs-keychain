// See home_drawing_logic.h.
#include "home_drawing_logic.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

void hd_span(int y, int *x0, int *n)
{
    float dy = y + 0.5f - HD_SIDE / 2, w = 234.0f * 234.0f - dy * dy;   // (the glass's 233, and one over)
    int half = w > 0 ? (int)ceilf(sqrtf(w)) : 0;
    if (half > HD_SIDE / 2) half = HD_SIDE / 2;
    *x0 = HD_SIDE / 2 - half;
    *n = 2 * half;
}

void hd_name(uint32_t id, bool moving, char *out, size_t n) { snprintf(out, n, ".%c%08u", moving ? 'm' : 'd', (unsigned)id); }
long hd_id(const char *name, bool *moving)
{
    if (!name || name[0] != '.' || (name[1] != 'd' && name[1] != 'm') || strlen(name) != 10) return -1;
    long v = 0;
    for (int i = 2; i < 10; i++) {
        if (name[i] < '0' || name[i] > '9') return -1;
        v = v * 10 + (name[i] - '0');
    }
    if (moving) *moving = name[1] == 'm';
    return v > 0 ? v : -1;
}

static void le16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
bool hd_head(hd_put_t put, void *ctx, int frames, int loop_ms, const uint16_t *pal)
{
    uint8_t h[19] = { 'P', 'S', 'P', 'R', pal ? 3 : 2, pal ? 1 : 0 };
    le16(h + 6, HD_SIDE);
    le16(h + 8, HD_SIDE);
    le16(h + 10, (unsigned)frames);
    le16(h + 12, (unsigned)(loop_ms > 65535 ? 65535 : loop_ms));
    if (!pal) return put(ctx, h, 14);
    le16(h + 14, HD_SIDE);   // one band, all the rows
    h[16] = 1;
    le16(h + 17, 256);
    return put(ctx, h, 19) && put(ctx, pal, 512);
}
bool hd_frame(hd_put_t put, void *ctx, const void *px, bool bytes)
{
    int one = bytes ? 1 : 2, x0, n;
    uint32_t len = 0;
    for (int y = 0; y < HD_SIDE; y++) { hd_span(y, &x0, &n); len += 4 + (uint32_t)(n * one); }
    uint8_t l[4] = { (uint8_t)len, (uint8_t)(len >> 8), (uint8_t)(len >> 16), (uint8_t)(len >> 24) };
    bool ok = put(ctx, l, 4);
    for (int y = 0; ok && y < HD_SIDE; y++) {
        uint8_t r[4];
        hd_span(y, &x0, &n);
        le16(r, (unsigned)x0);
        le16(r + 2, (unsigned)n);
        ok = put(ctx, r, 4) && put(ctx, (const uint8_t *)px + ((size_t)y * HD_SIDE + (size_t)x0) * (size_t)one, (size_t)(n * one));
    }
    return ok;
}
