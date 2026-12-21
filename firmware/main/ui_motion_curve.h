// The one motion curve (owner, 20 Dec 7:17-7:18 PM: "the same way that an audio form becomes a messages bubble ...
// just a standard library motion curve used across the framework"). Maths only, no LVGL: the voice message's fold
// (voicechat_logic.c), and every list that closes up or makes room (ui_motion.c) move on it.
#pragma once
#define UI_MOTION_FOLD_MS  650   // the voice message folding into its bubble
#define UI_MOTION_GLIDE_MS 350   // rows sliding to their new places

static inline float ui_motion_ease(float t)   // cubic in-out, t clamped to 0..1
{
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    float u = 2 - 2 * t;
    return t < 0.5f ? 4 * t * t * t : 1 - u * u * u / 2;
}
// How far is still to go at t (0..1): from `from` to 0. From rest: the curve. Given a new end mid-way it already has a
// speed (v, px per whole duration): then a cubic that carries it on, with no stop, and never past the end.
static inline float ui_motion_left(float t, float from, float v)
{
    if (t >= 1) return 0;
    if (t < 0) t = 0;
    if (from * v >= 0) return from * (1 - ui_motion_ease(t));   // at rest (or it was going the other way)
    float most = from < 0 ? -3 * from : 3 * from;               // faster than this it would overshoot
    if (v > most) v = most;
    if (v < -most) v = -most;
    return from * (1 - t * t * (3 - 2 * t)) + v * t * (1 - t) * (1 - t);
}
