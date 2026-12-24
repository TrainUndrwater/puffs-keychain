// ui_carousel_logic.h: the carousel's page choice, pure (host-tested). See ui_carousel.h.
#pragma once

// The page a let-go strip settles on: rest is where the flick would stop (the strip's x, gp_project), pages w px
// wide, n of them; one page a swipe from start, never past either end.
static inline int ui_carousel_page_after(float rest, int start, int n, float w)
{
    int page = rest > 0 ? 0 : (int)((-rest + w / 2) / w);
    if (page > start + 1) page = start + 1;
    if (page < start - 1) page = start - 1;
    if (page < 0) page = 0;
    if (page > n - 1) page = n - 1;
    return page;
}
