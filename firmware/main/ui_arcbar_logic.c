#include "ui_arcbar_logic.h"

bool arcbar_thumb(int top, int bottom, int view, arcbar_thumb_t *out)
{
    out->show = false;
    out->a0 = out->a1 = -ARCBAR_SPAN / 2;
    int t = top > 0 ? top : 0, b = bottom > 0 ? bottom : 0;
    if (view <= 0 || t + b <= 1) return false;          // it all fits
    long content = (long)t + b + view;
    int len = (int)((long)ARCBAR_SPAN * view / content);
    if (len < ARCBAR_MIN) len = ARCBAR_MIN;
    int over = (top < 0 ? -top : 0) + (bottom < 0 ? -bottom : 0);   // the rubber band past an end
    if (over) {
        len -= (int)((long)len * over / view);
        if (len < ARCBAR_MIN / 2) len = ARCBAR_MIN / 2;
    }
    int room = ARCBAR_SPAN - len;
    int at = (int)((long)room * t / (t + b));
    out->a0 = -ARCBAR_SPAN / 2 + at;
    out->a1 = out->a0 + len;
    out->show = true;
    return true;
}

int arcbar_deg(int tenths)
{
    int d = tenths >= 0 ? (tenths + 5) / 10 : -((-tenths + 5) / 10);
    return ((d % 360) + 360) % 360;
}
