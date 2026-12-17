// bell_anim.c: see bell_anim.h
#include "bell_anim.h"
#include <math.h>

float bell_angle_deg(int t)
{
    if (t < 0 || t >= BELL_SWING_MS) return 0;
    return BELL_SWING_DEG * expf(-t / BELL_DECAY_MS) * sinf(2.0f * (float)M_PI * t / BELL_PERIOD_MS);
}

float bell_clapper_deg(int t) { return (1.0f - BELL_CLAPPER_LAG) * bell_angle_deg(t); }

float bell_slash(bool on, int t)
{
    if (on) {
        if (t <= BELL_SLASH_IN0) return 0;
        if (t >= BELL_SLASH_IN1) return 1;
        return (float)(t - BELL_SLASH_IN0) / (BELL_SLASH_IN1 - BELL_SLASH_IN0);
    }
    if (t <= 0) return 1;
    if (t >= BELL_SLASH_OUT1) return 0;
    return 1.0f - (float)t / BELL_SLASH_OUT1;
}

int bell_frames(bool on) { return on ? BELL_ON_FRAMES : BELL_OFF_FRAMES; }
int bell_frame_ms(int i) { return i * BELL_FRAME_MS; }
