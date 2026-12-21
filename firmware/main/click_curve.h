// click_curve.h: the Click volume slider (0-100 %) as loudness. Pure maths, host-tested (test_click_curve.py)
#pragma once
#include <math.h>

#define CLICK_DB_RANGE 24.0f   // the 17 Dec curve: 1 .. 100 spans -24 dB .. 0 dB, even dB steps
// Owner, 20 Dec 6:17 PM: every click too loud, only about the bottom 20 % of the slider useful. The
// loudest quarter is gone (100 % now is the 17 Dec curve's 75, -6 dB) and the quiet end gets more of
// the travel: what was the bottom 20 % now takes the bottom third (34 %).
#define CLICK_TOP      75.0f
#define CLICK_BEND     1.25f

// the slider (1-100) as a position on the 17 Dec curve (1-75)
static inline float click_curve_pos(int pct)
{
    if (pct > 100) pct = 100;
    return 1.0f + (CLICK_TOP - 1.0f) * powf((pct - 1) / 99.0f, CLICK_BEND);
}
// the slider as a sample gain; 0 = silent
static inline float click_curve_gain(int pct)
{
    if (pct <= 0) return 0;
    return powf(10.0f, -CLICK_DB_RANGE * (100.0f - click_curve_pos(pct)) / 99.0f / 20.0f);
}
// a value saved for the 17 Dec curve as today's slider position: the same loudness, never louder
static inline int click_curve_from_old(int old)
{
    if (old <= 0) return 0;
    if (old >= (int)CLICK_TOP) return 100;
    return 1 + (int)(99.0f * powf((old - 1) / (CLICK_TOP - 1.0f), 1.0f / CLICK_BEND) + 0.001f);
}
