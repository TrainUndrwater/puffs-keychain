// draw_wait_logic.c: see draw_wait_logic.h
#include "draw_wait_logic.h"
#include <math.h>

#define PI_F 3.14159265f

static float ease(float x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
static uint32_t mix(uint32_t a, uint32_t b, float t)   // a to b
{
    uint32_t out = 0;
    for (int s = 16; s >= 0; s -= 8) {
        float x = (float)((a >> s) & 0xFF), y = (float)((b >> s) & 0xFF);
        out |= (uint32_t)(x + (y - x) * t + 0.5f) << s;
    }
    return out;
}

int dw_order(int cell) { return (cell * 29 + 7) % DW_N; }   // (29 and 48 share no factor: every turn once)
int dw_tiles(int permille) { return permille <= 0 ? 0 : permille >= 1000 ? DW_N : (permille * DW_N + 999) / 1000; }
uint32_t dw_tile_rgb(int cell, int age_ms)
{
    static const uint32_t tint[4] = { 0x4A3370, 0x563A80, 0x43306A, 0x604090 };
    uint32_t c = tint[((cell % DW_NX) * 3 + (cell / DW_NX) * 5) % 4];
    if (age_ms >= DW_TILE_MS) return c;
    if (age_ms <= 0) return DW_BG;
    float on = ease((float)age_ms / DW_TILE_MS);
    return mix(mix(DW_BG, c, on), 0xE3C4F7, 0.5f * (1 - on) * (on < 0.1f ? on * 10 : 1));   // (the flash comes up too, no jump)
}

#define ACROSS 0.78f
void dw_pencil(uint32_t t_ms, int *dx16, int *dy16, int *trail, int *trail_opa)
{
    float u = (float)(t_ms % DW_SCRIB_MS) / DW_SCRIB_MS, dx, dy;
    if (u < ACROSS) {
        float s = u / ACROSS;
        dx = -7.5f + 15 * s;
        dy = 5 * sinf(s * PI_F * 6) * (1 - 0.25f * s);
        *trail = (int)(s * DW_TRAIL);
        *trail_opa = 176;
    } else {
        float s = (u - ACROSS) / (1 - ACROSS);
        dx = 7.5f - 15 * ease(s);
        dy = -5 * sinf(ease(s) * PI_F);
        *trail = DW_TRAIL;
        *trail_opa = (int)(176 * (1 - s));
    }
    *dx16 = (int)lroundf(dx * 16);
    *dy16 = (int)lroundf(dy * 16);
}
void dw_trail_pt(int k, float *x, float *y)
{
    float s = (float)k / DW_TRAIL;
    *x = -18 + 15 * s;
    *y = 13 + 5 * sinf(s * PI_F * 6) * (1 - 0.25f * s);
}

int dw_bar_px(int permille) { return permille <= 0 ? 0 : DW_BAR_H + (permille > 1000 ? 1000 : permille) * (DW_BAR_W - DW_BAR_H) / 1000; }
int dw_bar_at(int from, int to, int age_ms) { return age_ms >= DW_BAR_MS ? to : age_ms <= 0 ? from : from + (to - from) * age_ms / DW_BAR_MS; }
