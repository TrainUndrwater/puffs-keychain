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

float drag_sheet_follow(float x, float d)
{
    if (x <= 0 || d <= 0) return x > 0 ? x : 0;
    float a = DRAG_SHEET_KNEE * d, w = DRAG_SHEET_BLEND * d, k = 1.0f - DRAG_SHEET_SLOW;
    if (x <= a) return x;
    if (x < a + w) {   // the slope eases from 1 to 0.6 on a smoothstep: f' = 1 - k * (3u^2 - 2u^3)
        float u = (x - a) / w;
        return a + w * (u - k * (u * u * u - u * u * u * u / 2.0f));
    }
    return a + w * (1.0f - k / 2.0f) + DRAG_SHEET_SLOW * (x - a - w);
}

bool drag_is_tap(int dx, int dy) { return dx * dx + dy * dy <= DRAG_TAP_SLOP * DRAG_TAP_SLOP; }
int drag_slide_decide(int dx, int dy)
{
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (ax * ax + ay * ay < DRAG_SLIDE_PX * DRAG_SLIDE_PX) return 0;
    return ay * 1000 <= ax * 700 ? 1 : -1;   // tan 35° = 0.700
}

int watch_pull_y(int dy)
{
    if (dy <= 0) return -466;
    float y = drag_sheet_follow((float)dy, 466.0f) - 466.0f;
    return y > 0 ? 0 : (int)y;
}
bool list_refill_needed(bool stale, int filled_page, int page, bool filled_grad, bool grad, long long age_ms)
{
    return stale || filled_page != page || filled_grad != grad || age_ms < 0 || age_ms > LIST_REFILL_MS;
}

bool close_edge_start(int y, int screen_h)
{
    return y >= screen_h - CLOSE_EDGE_PX;
}

bool close_swipe_ok(int dx, int dy)
{
    if (dy > -CLOSE_SWIPE_MIN_PX) return false;   // up at least 40 px
    return (dx < 0 ? -dx : dx) < -dy;              // more up than sideways
}

bool drag_pull_is_app(int y0, int band, bool on_list, int list_scroll_y)
{
    return y0 < band || !on_list || list_scroll_y <= 0;
}

bool drag_from_top(int y0) { return y0 < DRAG_TOP_PX; }
void drag_val_begin(drag_val_t *d, int v, int lo, int hi, int px, int p)
{
    *d = (drag_val_t){ .v = v < lo ? lo : v > hi ? hi : v, .lo = lo, .hi = hi, .px = px > 0 ? px : 1, .p = p };
}
int drag_val_move(drag_val_t *d, int p)
{
    d->v += (float)(p - d->p) * (d->hi - d->lo) / d->px;
    d->p = p;
    if (d->v < d->lo) d->v = d->lo;
    if (d->v > d->hi) d->v = d->hi;
    return (int)(d->v + 0.5f);   // (every slider's range is 0 or more)
}
