#include "drawer_edit_logic.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int de_order_find(const int8_t *order, int n, int8_t id)
{
    for (int i = 0; i < n; i++) if (order[i] == id) return i;
    return -1;
}

int de_order_parse(const char *saved, const int8_t *known, int nknown, int8_t *order)
{
    int n = 0;
    if (nknown > DE_MAX) nknown = DE_MAX;
    for (const char *p = saved ? saved : ""; *p;) {
        char *end;
        long v = strtol(p, &end, 10);
        if (end == p) { p++; continue; }
        p = end;
        if (v < -128 || v > 127) continue;
        if (de_order_find(known, nknown, (int8_t)v) < 0 || de_order_find(order, n, (int8_t)v) >= 0) continue;
        order[n++] = (int8_t)v;
    }
    for (int i = 0; i < nknown; i++) if (de_order_find(order, n, known[i]) < 0) order[n++] = known[i];
    return n;
}

void de_order_format(const int8_t *order, int n, char *out, size_t size)
{
    size_t at = 0;
    if (size) out[0] = 0;
    for (int i = 0; i < n && at + 1 < size; i++) {
        int w = snprintf(out + at, size - at, i ? ",%d" : "%d", order[i]);
        if (w < 0 || (size_t)w >= size - at) { out[at] = 0; break; }
        at += (size_t)w;
    }
}

void de_order_move(int8_t *order, int n, int from, int to)
{
    if (from < 0 || from >= n || to < 0 || to >= n || from == to) return;
    int8_t id = order[from];
    if (from < to) memmove(order + from, order + from + 1, (size_t)(to - from));
    else memmove(order + to + 1, order + to, (size_t)(from - to));
    order[to] = id;
}

// A part-filled last row sits centred (owner, 23 Dec 7:36 AM: "if there's a single icon on a single row, it'll be
// centered"): its c icons start (DE_COLS - c) half-columns in. Full rows don't move.
static int row_count(int r, int n)
{
    int last = n > 0 ? (n - 1) / DE_COLS : 0;
    return r < last ? DE_COLS : n - last * DE_COLS;
}
int de_slot_x(int slot, int n, int x0, int dx)
{
    int c = row_count(slot / DE_COLS, n);
    return x0 + dx * (slot % DE_COLS) + dx * (DE_COLS - c) / 2;
}
int de_slot_at(int x, int y, int n, int x0, int dx, int y0, int dy)
{
    if (n <= 0) return 0;
    int r = (int)lroundf((float)(y - y0) / dy), last = (n - 1) / DE_COLS;
    if (r < 0) r = 0;
    if (r > last) r = last;
    int cnt = row_count(r, n);
    int c = (int)lroundf((float)(x - x0 - dx * (DE_COLS - cnt) / 2) / dx);
    if (c < 0) c = 0;
    if (c >= cnt) c = cnt - 1;
    return r * DE_COLS + c;
}

float de_angle(uint32_t ms, uint32_t phase)
{
    return DE_SWING_DEG * sinf(6.2831853f * (float)((ms + phase) % (2 * DE_HALF_MS)) / (2 * DE_HALF_MS));
}
int de_sway(uint32_t ms, uint32_t phase)
{
    return (int)lroundf(DE_SWAY_PX * de_angle(ms, phase) / DE_SWING_DEG);
}
float de_level_deg(int k, int levels)
{
    if (levels <= 1) return 0;
    return -DE_SWING_DEG + 2 * DE_SWING_DEG * k / (levels - 1);
}
int de_level(float deg, int levels)
{
    if (levels <= 1) return 0;
    int k = (int)lroundf((deg + DE_SWING_DEG) * (levels - 1) / (2 * DE_SWING_DEG));
    return k < 0 ? 0 : k >= levels ? levels - 1 : k;
}
int de_levels_for(size_t bytes, int n, size_t frame)
{
    for (int l = DE_LEVELS_MAX; l >= 3; l -= 2)
        if ((size_t)n * l * frame <= bytes) return l;
    return 1;
}
int de_make_order(int i, int levels)
{
    // 9: 0 8, 2 6, 1 7, 3 5 (the middle one, 4, is the upright picture itself)
    static const int8_t o9[] = { 0, 8, 2, 6, 1, 7, 3, 5 }, o7[] = { 0, 6, 1, 5, 2, 4 }, o5[] = { 0, 4, 1, 3 }, o3[] = { 0, 2 };
    const int8_t *o = levels == 9 ? o9 : levels == 7 ? o7 : levels == 5 ? o5 : o3;
    int n = levels - 1;
    return levels >= 3 && i >= 0 && i < n ? o[i] : -1;
}

void de_rotate565a8(const uint8_t *src, int sw, int sh, uint8_t *dst, int dw, int dh, float deg, float scale)
{
    const uint16_t *sc = (const uint16_t *)src;
    const uint8_t *sa = src + (size_t)sw * sh * 2;
    uint16_t *dc = (uint16_t *)dst;
    uint8_t *da = dst + (size_t)dw * dh * 2;
    float r = deg * (float)M_PI / 180.0f, cs = cosf(r) / scale, sn = sinf(r) / scale;
    float scx = (sw - 1) / 2.0f, scy = (sh - 1) / 2.0f, dcx = (dw - 1) / 2.0f, dcy = (dh - 1) / 2.0f;
    for (int y = 0; y < dh; y++) {
        for (int x = 0; x < dw; x++) {
            float fx = x - dcx, fy = y - dcy;
            float u = cs * fx + sn * fy + scx, v = -sn * fx + cs * fy + scy;   // the inverse turn: where it came from
            int x0 = (int)floorf(u), y0 = (int)floorf(v);
            float tx = u - x0, ty = v - y0;
            float aw = 0, rs = 0, gs = 0, bs = 0;
            for (int k = 0; k < 4; k++) {
                int xx = x0 + (k & 1), yy = y0 + (k >> 1);
                if (xx < 0 || yy < 0 || xx >= sw || yy >= sh) continue;
                float w = ((k & 1) ? tx : 1 - tx) * ((k >> 1) ? ty : 1 - ty) * sa[yy * sw + xx];
                if (w <= 0) continue;
                uint16_t c = sc[yy * sw + xx];
                aw += w;
                rs += w * (c >> 11);
                gs += w * ((c >> 5) & 63);
                bs += w * (c & 31);
            }
            size_t i = (size_t)y * dw + x;
            if (aw <= 0) { dc[i] = 0; da[i] = 0; continue; }
            int R = (int)(rs / aw + 0.5f), G = (int)(gs / aw + 0.5f), B = (int)(bs / aw + 0.5f);
            dc[i] = (uint16_t)((R << 11) | (G << 5) | B);
            int a = (int)(aw + 0.5f);
            da[i] = (uint8_t)(a > 255 ? 255 : a);
        }
    }
}
