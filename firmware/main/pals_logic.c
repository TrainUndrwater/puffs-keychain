#include "pals_logic.h"

int pals_tap_action(int moved_px, int x, int y)
{
    if (moved_px >= PAL_TAP || moved_px <= -PAL_TAP) return 2;   // a swipe browses, never picks
    if (y < PAL_Y - PAL_BIG / 2 || y > PAL_Y + PAL_BIG / 2) return 2;
    if (x > 233 + PAL_BIG / 2) return 1;
    if (x < 233 - PAL_BIG / 2) return -1;
    return 0;
}

bool pals_switch_fits(size_t free_now, size_t own_now, int new_w, int new_h)
{
    size_t need = (size_t)new_w * new_h * 2 * 2;
    return free_now + own_now >= need + PAL_SWITCH_FLOOR;
}

int pal_push_for(int h, int dy, int head_y, int top_min)
{
    int top = (h == 380 ? 466 - h + dy : (466 - h) / 2) + head_y;
    return top < top_min ? top_min - top : 0;
}
