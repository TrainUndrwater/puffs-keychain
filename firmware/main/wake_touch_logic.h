// wake_touch_logic.h: the touch that wakes the resting screen (31 Dec). It only wakes: nothing under it is pressed until it has
// lifted. And while the chip sleeps its line alone tells of it: a short tap is over before the glass can be read again. Pure
#pragma once
#include <stdbool.h>
#include <stdint.h>
#define WT_UP_MS   60     // lifted for this long: the next touch counts again
#define WT_LINE_MS 250    // woken by the line: the finger may be read a little later, still the same touch
#define WT_DEAF_US 200000 // the line as our own chip goes to sleep: not listened to

typedef struct { bool eat, was; int64_t up; } wt_t;   // up: lifted since (ms)
static inline void wt_line(wt_t *w, int64_t now) { w->eat = true; w->up = now + WT_LINE_MS - WT_UP_MS; }
// each read of the glass. resting: the time is up, on its way there, or it's dark. True: say nothing is touched
static inline bool wt_read(wt_t *w, int64_t now, bool down, bool resting)
{
    if (down && !w->was && resting) w->eat = true;
    if (!w->eat) { w->was = down; return false; }
    if (down) w->up = 0;
    else if (!w->up) w->up = now;
    else if (now - w->up >= WT_UP_MS) w->eat = false;
    w->was = down;
    return down;
}
// The chip comes up: was it a touch? low, seen: its line now, and since it was last asked. pin: a pin woke it; with the button up
// and the motion sensor quiet that was the touch's, its pulse already over
static inline bool wt_woke(bool low, bool seen, bool pin, bool button, bool moved) { return low || seen || (pin && !button && !moved); }
