#include "pals_logic.h"

int pals_tap_action(int moved_px, int x, int y)
{
    if (moved_px >= PAL_TAP || moved_px <= -PAL_TAP) return 2;   // a swipe browses, never picks
    if (y < PAL_Y - PAL_BIG / 2 || y > PAL_Y + PAL_BIG / 2) return 2;
    if (x > 233 + PAL_BIG / 2) return 1;
    if (x < 233 - PAL_BIG / 2) return -1;
    return 0;
}
