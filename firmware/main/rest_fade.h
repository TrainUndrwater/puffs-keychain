#pragma once
// The way into the sleep clock (30 Dec), one second instead of a cut: how bright, how dark, and the pixels. No LVGL, no hardware.
// 31 Dec: nothing lies over the screen for it any more (a see-through cover had everything under it drawn again at each step,
// four screens' worth a picture, 13-17 pictures a second). The panel's own level carries it, a short command a step; from home
// only the face is darkened, as its own frames are copied out, and the clock is never touched. From an app there is no picture
// at all: the panel goes to 0, home's clock is put there unseen, and the panel comes up on it.
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define REST_FADE_MS 1000
#define REST_FADE_TICK_MS 16    // the panel's step
#define REST_FADE_STEP_MS 66    // a face that stands still: its picture's step (one that plays: its own frames)
#define REST_FADE_ALONE .2f     // home's buttons and bars go here, at once
#define REST_FADE_FACE .85f     // the face or drawing is black by here
#define REST_FADE_TOP .45f      // from an app: the panel is at 0 by here
#define REST_FADE_DARK .5f      // ... and home's clock is put there
#define REST_FADE_N 32          // black (5 bits: all the panel's red and blue have)

typedef struct { int face; bool alone; } rest_fade_t;   // home's picture: the face's way to black, 0..REST_FADE_N; only face and clock are drawn

static inline float rest_smooth(float t) { return t <= 0 ? 0 : t >= 1 ? 1 : t * t * (3 - 2 * t); }
static inline rest_fade_t rest_fade_at(float t)
{
    return (rest_fade_t){ .face = (int)(rest_smooth(t / REST_FADE_FACE) * REST_FADE_N + .5f), .alone = t >= REST_FADE_ALONE };
}
// Stopped at from: the face the same way back, all of it over at t 1; the buttons are there at once
static inline rest_fade_t rest_fade_back(rest_fade_t from, float t)
{
    return (rest_fade_t){ .face = (int)(from.face * (t <= 0 ? 1 : t >= 1 ? 0 : 1 - t) + .5f) };
}
// The panel's level at t (what it gets, of 255), even steps for the eye: along the 2.2 curve
static inline float rest_fade_even(int from, int to, float t)
{
    if (t <= 0 || from == to) return t <= 0 ? from : to;
    if (t >= 1) return to;
    const float a = powf(from, 1 / 2.2f), b = powf(to, 1 / 2.2f);
    return powf(a + (b - a) * rest_smooth(t), 2.2f);
}
// ... and from an app down to 0 and up again on the way: as dark as its picture was when that was darkened (v of a pixel is
// v to the 2.2 of its light)
static inline int rest_fade_level(bool home, int from, int to, float t)
{
    const float l = rest_fade_even(from, to, t);
    if (home) return (int)(l + .5f);
    const float v = t < REST_FADE_DARK ? 1 - rest_smooth(t / REST_FADE_TOP) : rest_smooth((t - REST_FADE_DARK) / (1 - REST_FADE_DARK));
    return (int)(l * powf(v, 2.2f) + .5f);
}
// Two pixels (RGB565) toward black, k of 32 left
static inline uint32_t rest_fade_two(uint32_t w, uint32_t k)
{
    return ((w & 0x07E0F81F) * k >> 5 & 0x07E0F81F) | ((w >> 5 & 0x07C0F83F) * k & 0xF81F07E0);
}
// n pixels of s to d, on the way to black: 0 as they are, REST_FADE_N black. d may be s
static inline void rest_fade_copy(uint16_t *d, const uint16_t *s, int n, int black)
{
    if (black >= REST_FADE_N) { memset(d, 0, (size_t)n * 2); return; }
    if (black <= 0) { if (d != s) memcpy(d, s, (size_t)n * 2); return; }
    const uint32_t k = REST_FADE_N - black;
    if (n > 0 && (uintptr_t)d & 2) { *d++ = (uint16_t)rest_fade_two(*s++, k); n--; }
    for (; n > 1; n -= 2, d += 2, s += 2) {   // (s may be off by a pixel: read as two)
        const uint32_t w = s[0] | (uint32_t)s[1] << 16;
        *(uint32_t *)(void *)d = w ? rest_fade_two(w, k) : 0;
    }
    if (n > 0) *d = (uint16_t)rest_fade_two(*s, k);
}
// A pixel of the clock the face hides comes through as the face goes: its colour c at alpha a, added to the darkened face p
static inline uint16_t rest_fade_through(uint16_t p, uint16_t c, int a, int black)
{
    const int t = a * black;   // of 255 * 32
    return (uint16_t)(p + (((c >> 11) * t + 4080) / 8160 << 11) + (((c >> 5 & 63) * t + 4080) / 8160 << 5) + ((c & 31) * t + 4080) / 8160);
}
