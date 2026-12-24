// ui_carousel.c: see ui_carousel.h
#include "ui_carousel.h"

float ui_carousel_follow(float x, int n, float w)
{
    float lo = -w * (n - 1);
    if (x > 0) return gp_rubber(x, w);
    if (x < lo) return lo - gp_rubber(lo - x, w);
    return x;
}

int ui_carousel_target(float x, float v, int start, int n, float w)
{
    return ui_carousel_page_after(gp_project(x, v), start, n, w);
}

void ui_carousel_settle(void *obj, gp_apply_cb apply, gp_done_cb done, float x, int page, float w, float v)
{
    gp_spring(obj, apply, done, x, -w * page, v, UI_CAROUSEL_RESPONSE, UI_CAROUSEL_DAMPING);
}
