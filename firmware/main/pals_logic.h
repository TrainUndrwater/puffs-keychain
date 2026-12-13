// The Pals picker's tap rule, without LVGL (host tests compile pals_logic.c)
#pragma once
#define PAL_BIG 300   // the middle pal, px (tap-to-pick, owner 13 Dec)
#define PAL_Y   224   // picture centre: name above (y 44), dots (384) and the hint (404) below
#define PAL_TAP 24    // a touch that moves less than this is a tap (ui_drag threshold); more is a swipe
// 0 picks the middle pal; +1/-1 brings the right/left neighbour to the middle (a second tap picks
// it); 2 nothing: moved too far to be a tap (a swipe browses, never picks) or off the pictures
int pals_tap_action(int moved_px, int x, int y);
