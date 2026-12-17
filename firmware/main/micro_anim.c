// micro_anim.c: see micro_anim.h
#include "micro_anim.h"
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static float ease_out_cubic(float x) { x = 1 - clamp01(x); return 1 - x * x * x; }
static float ease_in_out_cubic(float x)
{
    x = clamp01(x);
    return x < 0.5f ? 4 * x * x * x : 1 - powf(-2 * x + 2, 3) / 2;
}

// 0 -> peak over the first 60%, then peak -> 1
static float pop(int t, int dur, float peak)
{
    if (t <= 0) return 0;
    if (t >= dur) return 1;
    float x = (float)t / dur;
    if (x < 0.6f) return peak * ease_out_cubic(x / 0.6f);
    return peak + (1 - peak) * ease_in_out_cubic((x - 0.6f) / 0.4f);
}

// ---- #2
float ma_added_scale(int t) { return pop(t, MA_ADDED_POP_MS, MA_ADDED_PEAK); }

float ma_added_opa(int t)
{
    if (t < MA_ADDED_HOLD_MS) return 1;
    if (t >= MA_ADDED_TOTAL_MS) return 0;
    return 1 - (float)(t - MA_ADDED_HOLD_MS) / MA_ADDED_FADE_MS;
}

float ma_tick(int t) { return ease_out_cubic((float)(t - MA_TICK_T0) / MA_TICK_MS) * (t > MA_TICK_T0); }

// 8 bits fan out upward (-165..-15 degrees), each its own speed
void ma_confetti(int i, int t, float *dx, float *dy, float *opa)
{
    static const float ang[MA_CONFETTI_N] = { -165, -140, -115, -95, -80, -60, -38, -15 };   // degrees, 0 = right
    static const float spd[MA_CONFETTI_N] = { 210, 250, 230, 270, 260, 240, 265, 215 };      // px/s
    const float g = 800.0f;   // px/s^2, down
    const float r0 = MA_ADDED_D * 0.42f;   // they start from the circle's edge
    if (i < 0 || i >= MA_CONFETTI_N || t <= 0 || t >= MA_CONFETTI_MS) {
        *dx = *dy = 0;
        *opa = 0;
        return;
    }
    float s = t / 1000.0f, a = ang[i] * (float)M_PI / 180.0f;
    *dx = cosf(a) * (r0 + spd[i] * s);
    *dy = sinf(a) * (r0 + spd[i] * s) + 0.5f * g * s * s;
    float x = (float)t / MA_CONFETTI_MS;
    *opa = x < 0.45f ? 1 : 1 - (x - 0.45f) / 0.55f;   // full, then fading to nothing at the end
}

// ---- #3
float ma_shake_x(int t)
{
    if (t <= 0 || t >= MA_SHAKE_MS) return 0;
    float x = (float)t / MA_SHAKE_MS;
    return MA_SHAKE_AMP * (1 - x) * sinf(2 * (float)M_PI * MA_SHAKE_CYCLES * x);
}

// ---- #4
float ma_bolt_scale(int t) { return pop(t, MA_BOLT_MS, MA_BOLT_PEAK); }

float ma_ring(int t, float *opa)
{
    float x = clamp01((float)t / MA_RING_MS);
    *opa = t <= 0 || t >= MA_RING_MS ? 0 : 1 - x;
    return 1 + (MA_RING_GROW - 1) * ease_out_cubic(x);
}

// ---- #5: a 300 ms slide that ends a few px past the end, then a small spring back
float ma_squish_pos(int t, float travel)
{
    float over = travel > 0 ? MA_SQUISH_OVER_PX / travel : 0;
    if (t <= 0) return 0;
    if (t < MA_SQUISH_SLIDE_MS) return (1 + over) * ease_in_out_cubic((float)t / MA_SQUISH_SLIDE_MS);
    if (t >= MA_SQUISH_MS) return 1;
    float u = (float)(t - MA_SQUISH_SLIDE_MS) / MA_SQUISH_SETTLE_MS;   // 0..1
    // a damped half-and-a-bit swing back: from +over, through a small dip, to rest
    return 1 + over * expf(-3.0f * u) * cosf(1.5f * (float)M_PI * u) * (1 - u);
}

float ma_squish_w(int t)
{
    if (t <= 0 || t >= MA_SQUISH_SLIDE_MS) return 1;
    return 1 + MA_SQUISH_STRETCH * sinf((float)M_PI * t / MA_SQUISH_SLIDE_MS);
}

// ---- #10
float ma_unfurl(int t)
{
    if (t <= 0) return 0;
    if (t >= MA_UNFURL_MS) return 1;
    float x = (float)t / MA_UNFURL_MS - 1, c1 = MA_UNFURL_BACK, c3 = c1 + 1;
    return 1 + c3 * x * x * x + c1 * x * x;
}

float ma_retract(int t)
{
    if (t <= 0) return 1;
    if (t >= MA_RETRACT_MS) return 0;
    float x = (float)t / MA_RETRACT_MS;
    return 1 - x * x;
}

// ---- Action animations
float ma_press_scale(int t, bool yes)
{
    if (t <= 0) return 1;
    if (t < MA_PRESS_IN_MS) return 1 - (1 - MA_PRESS_SQUISH) * ease_out_cubic((float)t / MA_PRESS_IN_MS);
    if (yes) {
        if (t >= MA_YES_MS) return 1;
        // 0.92 -> 1.03 -> 1 (the pop's shape, from the squish)
        float k = pop(t - MA_PRESS_IN_MS, MA_YES_MS - MA_PRESS_IN_MS, 1 + (MA_YES_PEAK - 1) / (1 - MA_PRESS_SQUISH));
        return MA_PRESS_SQUISH + (1 - MA_PRESS_SQUISH) * k;
    }
    if (t >= MA_PRESS_IN_MS + MA_NO_BACK_MS) return 1;
    return MA_PRESS_SQUISH + (1 - MA_PRESS_SQUISH) * ease_out_cubic((float)(t - MA_PRESS_IN_MS) / MA_NO_BACK_MS);
}

float ma_press_word(int t) { return 1 - clamp01((float)t / MA_PRESS_FADE_MS); }

float ma_mark(int t) { return t <= MA_MARK_T0 ? 0 : ease_out_cubic((float)(t - MA_MARK_T0) / MA_MARK_MS); }

float ma_no_x(int t)
{
    int s = t - MA_PRESS_IN_MS - MA_NO_BACK_MS;
    if (s <= 0 || s >= MA_NO_SHAKE_MS) return 0;
    float x = (float)s / MA_NO_SHAKE_MS;
    return MA_NO_SHAKE_AMP * (1 - x) * sinf(2 * (float)M_PI * 2 * x);   // two shakes, decaying
}

float ma_todo_box(int t) { return pop(t, MA_TODO_BOX_MS, 1.1f); }
float ma_todo_tick(int t) { return t <= MA_TODO_TICK_T0 ? 0 : ease_out_cubic((float)(t - MA_TODO_TICK_T0) / MA_TODO_TICK_MS); }
float ma_todo_line(int t) { return t <= MA_TODO_LINE_T0 ? 0 : ease_in_out_cubic((float)(t - MA_TODO_LINE_T0) / MA_TODO_LINE_MS); }

// ---- E / G
float ma_flap(int t) { return ease_in_out_cubic((float)(t - MA_FLAP_T0) / MA_FLAP_MS); }
float ma_seal(int t) { return t <= MA_SEAL_T0 ? 0 : pop(t - MA_SEAL_T0, MA_SEAL_MS, 1.15f); }

float ma_rattle_deg(int t)
{
    int s = t - MA_RATTLE_T0;
    if (s <= 0 || s >= MA_RATTLE_MS) return 0;
    float x = (float)s / MA_RATTLE_MS;
    return MA_RATTLE_DEG * (1 - x) * sinf(2 * (float)M_PI * 4 * x);
}

float ma_hop(int t)
{
    int s = t - MA_RATTLE_T0;
    if (s <= 0 || s >= MA_RATTLE_MS) return 0;
    return -MA_HOP_PX * sinf((float)M_PI * s / MA_RATTLE_MS);
}

void ma_z(int t, float *rise, float *opa)
{
    float x = (float)(t - MA_Z_T0) / MA_Z_MS;
    if (x <= 0 || x >= 1) { *rise = 0; *opa = 0; return; }
    *rise = MA_Z_RISE * ease_out_cubic(x);
    *opa = x < 0.4f ? x / 0.4f : 1 - (x - 0.4f) / 0.6f;
}
