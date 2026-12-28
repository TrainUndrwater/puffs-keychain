#pragma once
// The toast (nav_toast; 27 Dec 2:10 PM: "Couldn't get the call ready. Try again." on home was one line wider than
// the glass, a grey strip cut off at both sides). Now a pill inside the round panel: text wrapped at TOAST_TEXT_W,
// at most two lines (a smaller font, then dots, if longer). Pure: tests/host/test_call_gate.py
#include <stdbool.h>

#define TOAST_PANEL   466   // the round glass
#define TOAST_TEXT_W  270   // the text's widest line
#define TOAST_PAD_H   22
#define TOAST_PAD_V   12
#define TOAST_BOTTOM  70    // its bottom edge this far above the panel's
#define TOAST_LINES   2

// a w x h rounded box (corner radius r; r >= h/2: a pill) with its bottom bottom_gap above the panel's, centred:
// all of it inside the circle (each corner's arc centre at most panel/2 - r from the middle)
static inline bool toast_inside(int w, int h, int r, int bottom_gap, int panel)
{
    if (r > h / 2) r = h / 2;
    if (r > w / 2) r = w / 2;
    long R = panel / 2, cx = w / 2 - r, top = panel - bottom_gap - h, bot = panel - bottom_gap;
    long dy1 = top + r - R, dy2 = bot - r - R;
    long d1 = cx * cx + dy1 * dy1, d2 = cx * cx + dy2 * dy2, lim = (R - r) * (R - r);
    return top >= 0 && d1 <= lim && d2 <= lim;
}
