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
