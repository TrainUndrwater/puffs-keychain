#include "drag_logic.h"

bool drag_settle_open(float start, float pos, float v, float d)
{
    float moved = pos - start;
    // a quarter of the travel completes it, even when a stalled frame left the flick's
    // speed looking slow (chat took several swipes to open on the beta, owner 13 Dec 1:30 PM)
    if ((moved >= d / 4 && v >= 0) || (moved <= -d / 4 && v <= 0)) return moved > 0;
    const float r = 0.998f;   // gp_project's friction
    return pos + v * r / (1.0f - r) > d / 2;
}

bool watch_swipe_ours(bool list, int scroll_bottom, int y)
{
    return (list && scroll_bottom <= 2) || y >= DRAG_HOME_STRIP_Y;
}

#include <math.h>
float drag_rubber(float x)
{
    if (x <= 0) return 0;
    return DRAG_RUBBER_D * (1.0f - 1.0f / (x * 0.55f / DRAG_RUBBER_D + 1.0f));
}
float drag_rubber_raw(float s)
{
    if (s <= 0) return 0;
    if (s >= DRAG_RUBBER_D * 0.999f) s = DRAG_RUBBER_D * 0.999f;
    return (DRAG_RUBBER_D / 0.55f) * (1.0f / (1.0f - s / DRAG_RUBBER_D) - 1.0f);
}
float drag_rubber_back(float t)
{
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    return (1.0f - expf(-5.0f * t)) / (1.0f - expf(-5.0f));
}
