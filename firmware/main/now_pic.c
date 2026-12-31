// now_pic.c: see now_pic.h
#include "now_pic.h"
#include <math.h>
#include <string.h>

static uint16_t to565(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3); }
#define SKY_S 1.3f           // the sky's things were drawn for a 374 x 72 card: this much larger here (placed for a row 108 high: a lower one shows its middle), held to the right
static float cover_of(float d) { d *= SKY_S; return d <= -0.5f ? 1 : d >= 0.5f ? 0 : 0.5f - d; }   // of a pixel, d px from the edge

typedef struct { float c[3]; } rgb_t;
static rgb_t rgb(uint32_t c) { return (rgb_t){ { (float)(c >> 16 & 255), (float)(c >> 8 & 255), (float)(c & 255) } }; }
static void over(rgb_t *p, uint32_t c, float a)
{
    rgb_t q = rgb(c);
    if (a > 0) for (int i = 0; i < 3; i++) p->c[i] += (q.c[i] - p->c[i]) * a;
}
// The cloud (M12 34a12 12 0 0 1 0-24 19 19 0 0 1 36-3 14 14 0 0 1 10 27z): three discs and the body between them
static float disc(float x, float y, float cx, float cy, float r) { return hypotf(x - cx, y - cy) - r; }
static float cloud(float x, float y)
{
    float d = fminf(disc(x, y, 12, 22, 12), fminf(disc(x, y, 30.45f, 14.6f, 19), disc(x, y, 53.5f, 20.6f, 14)));
    float bx = fmaxf(12 - x, x - 58), by = fmaxf(10 - y, y - 34);
    d = fminf(d, fmaxf(bx, by));
    return fmaxf(d, y - 34);   // flat underneath
}
static void cloud_on(rgb_t *p, float x, float y, float at_x, float at_y, float s, float a)
{
    over(p, 0xFFFFFF, a * cover_of(cloud((x - at_x) / s, (y - at_y) / s) * s));
}
typedef struct { float x, y, r, a; } dot_t;
static const dot_t STAR[12] = {
    { 298, 14, 1.3f, .7f }, { 306, 52, 1.0f, .5f }, { 318, 9, .9f, .55f }, { 331, 62, 1.5f, .8f }, { 343, 12, 1.8f, .9f }, { 349, 36, 1.1f, .6f },
    { 357, 55, 2.1f, 1.f }, { 361, 22, 1.2f, .65f }, { 369, 41, .8f, .4f }, { 296, 34, .9f, .45f }, { 352, 4, .8f, .4f }, { 344, 49, 1.0f, .5f } };
static const dot_t FLAKE[14] = {
    { 299, 54, 2.6f, .9f }, { 305, 20, 1.8f, .7f }, { 311, 64, 1.8f, .65f }, { 316, 40, 3.4f, .95f }, { 323, 57, 2.2f, .8f }, { 327, 14, 1.6f, .6f }, { 333, 47, 2.0f, .75f },
    { 338, 65, 3.0f, .9f }, { 344, 28, 2.4f, .85f }, { 349, 52, 4.0f, 1.f }, { 355, 12, 2.0f, .7f }, { 359, 38, 1.8f, .65f }, { 364, 61, 2.4f, .8f }, { 369, 24, 3.0f, .9f } };
static const dot_t DROP[11] = {   // where a streak starts (its top); r: unused
    { 304, 46, 0, .6f }, { 311, 30, 0, .45f }, { 316, 52, 0, .75f }, { 323, 41, 0, .5f }, { 329, 55, 0, .65f }, { 335, 36, 0, .7f },
    { 341, 49, 0, .4f }, { 348, 33, 0, .55f }, { 354, 54, 0, .75f }, { 361, 42, 0, .6f }, { 369, 28, 0, .35f } };
static float streak(float x, float y, const dot_t *d)   // 12 px long, 3.6 to the left as it falls, 2.2 wide, round ends
{
    const float vx = -3.6f, vy = 11.4f;
    float t = ((x - d->x) * vx + (y - d->y) * vy) / (vx * vx + vy * vy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypotf(x - d->x - t * vx, y - d->y - t * vy) - 1.1f;
}

now_sky_t now_sky(int code, int is_day)
{
    if (code < 0 || is_day < 0) return SKY_NONE;
    if (code <= 1) return is_day ? SKY_SUN : SKY_NIGHT;
    if (code == 2 || code == 3 || code == 45 || code == 48) return SKY_CLOUD;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return SKY_SNOW;
    if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82) || (code >= 95 && code <= 99)) return SKY_RAIN;
    return SKY_NONE;
}

void now_sky_draw(uint16_t *px, now_sky_t k)
{
    static const uint32_t COL[SKY_N][2] = { { 0x242428, 0x242428 }, { 0x1C5FAE, 0x5FB0EE }, { 0x46596E, 0x8294A8 },
                                            { 0x26364A, 0x536B84 }, { 0x4B6381, 0x9FB3C9 }, { 0x0A1233, 0x2F3270 } };
    if (k < 0 || k >= SKY_N) k = SKY_NONE;
    rgb_t a = rgb(COL[k][0]), b = rgb(COL[k][1]);
    for (int yi = 0; yi < NOW_PIC_H; yi++)
        for (int xi = 0; xi < NOW_PIC_W; xi++) {
            float x = 374 - (NOW_PIC_W - xi - 0.5f) / SKY_S, y = (yi + 0.5f + (108 - NOW_PIC_H) / 2) / SKY_S - 5, t = (xi + 0.5f) / NOW_PIC_W;
            rgb_t p;
            for (int i = 0; i < 3; i++) p.c[i] = a.c[i] + (b.c[i] - a.c[i]) * t;
            if (x > 235) switch (k) {
            case SKY_SUN: {
                float d = hypotf(x - 312, y - 30);
                static const float GLOW[3] = { 3.4f, 2.4f, 1.6f };
                for (int i = 0; i < 3; i++) over(&p, 0xFFE9A6, 0.16f * cover_of(d - 19 * GLOW[i]));
                over(&p, 0xFFD75E, cover_of(d - 19));
                cloud_on(&p, x, y, 326, 36, 0.7f, 0.75f);
                break;
            }
            case SKY_CLOUD: cloud_on(&p, x, y, 290, 8, 1.25f, 0.42f); break;
            case SKY_RAIN:
                cloud_on(&p, x, y, 290, 8, 1.25f, 0.28f);
                for (int i = 0; i < 11; i++) over(&p, 0xBFE0FF, DROP[i].a * cover_of(streak(x, y, &DROP[i])));
                break;
            case SKY_SNOW:
                cloud_on(&p, x, y, 290, 8, 1.25f, 0.42f);
                for (int i = 0; i < 14; i++) over(&p, 0xFFFFFF, FLAKE[i].a * cover_of(disc(x, y, FLAKE[i].x, FLAKE[i].y, FLAKE[i].r)));
                break;
            case SKY_NIGHT:
                for (int i = 0; i < 12; i++) over(&p, 0xFFFFFF, STAR[i].a * cover_of(disc(x, y, STAR[i].x, STAR[i].y, STAR[i].r)));
                over(&p, 0xFDF0C4, cover_of(fmaxf(disc(x, y, 322, 36, 18), -disc(x, y, 330, 30, 15))));
                break;
            default: break;
            }
            // 4 x 4 ordered: five bits a colour band over 430 px
            static const uint8_t D[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
            float o = D[(yi & 3) * 4 + (xi & 3)] / 16.0f;
            int c[3];
            for (int i = 0; i < 3; i++) { float v = p.c[i] + o * (i == 1 ? 4 : 8) - (i == 1 ? 2 : 4); c[i] = v < 0 ? 0 : v > 255 ? 255 : (int)v; }
            px[yi * NOW_PIC_W + xi] = to565(c[0], c[1], c[2]);
        }
}

uint32_t now_card_dark(uint32_t col)   // white words need 4.5:1 on it: relative luminance 0.18 at most; and never pure black
{
    rgb_t c = rgb(col);
    for (int i = 0; i < 20; i++) {
        float l = 0;
        static const float W[3] = { .2126f, .7152f, .0722f };
        for (int k = 0; k < 3; k++) l += W[k] * powf(c.c[k] / 255, 2.2f);
        if (l <= 0.15f) break;
        for (int k = 0; k < 3; k++) c.c[k] *= 0.9f;
    }
    for (int k = 0; k < 3; k++) if (c.c[k] < 0x1C) c.c[k] = 0x1C;
    return (uint32_t)c.c[0] << 16 | (uint32_t)c.c[1] << 8 | (uint32_t)c.c[2];
}

void now_music_draw(uint16_t *px, const uint16_t *cover, int n, uint32_t col, bool flat)
{
    rgb_t c = rgb(flat ? col : now_card_dark(col));
    int x0 = (n - NOW_COVER_W) / 2, y0 = (n - NOW_PIC_H) / 2;
    for (int y = 0; y < NOW_PIC_H; y++) {
        if (cover) memcpy(px + y * NOW_PIC_W, cover + (y0 + y) * n + x0, NOW_COVER_W * 2);
        for (int x = cover ? NOW_COVER_W : 0; x < NOW_PIC_W; x++) {
            float k = flat ? 1 : 1 - 0.55f * (float)(x - NOW_COVER_W) / (NOW_PIC_W - NOW_COVER_W);   // darker to the right
            if (k > 1) k = 1;
            static const uint8_t D[4] = { 0, 4, 6, 2 };
            int o = D[(y & 1) * 2 + (x & 1)];
            int v[3];
            for (int i = 0; i < 3; i++) { v[i] = (int)(c.c[i] * k) + (i == 1 ? o / 2 : o); if (v[i] > 255) v[i] = 255; }
            px[y * NOW_PIC_W + x] = to565(v[0], v[1], v[2]);
        }
    }
}
