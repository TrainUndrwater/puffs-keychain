// The Pals picker's tap rule, without LVGL (host tests compile pals_logic.c)
#pragma once
// 10 % smaller and lower (owner photo, 19 Dec 7:27 AM: the status bar cut the top off the pal's name):
// the name sits below the status bar, the pal under it; the old 300 px preview.bin is shrunk to
// 270 once at load and saved (pal_preview), so nothing is scaled per frame
#define PAL_BIG 270   // the middle pal, px (tap-to-pick, owner 13 Dec)
#define PAL_Y   248   // picture centre: name above (PAL_TITLE_Y), dots (408) and the hint (430) below
#define PAL_TITLE_Y 82   // the name's centre: Inter Bold 28 (35 px line) starts at 64, under the grab bar (48..54)
#define PAL_TAP 24    // a touch that moves less than this is a tap (ui_drag threshold); more is a swipe
// 0 picks the middle pal; +1/-1 brings the right/left neighbour to the middle (a second tap picks
// it); 2 nothing: moved too far to be a tap (a swipe browses, never picks) or off the pictures
int pals_tap_action(int moved_px, int x, int y);

// A pal drawn at another size needs two new frame buffers (2 x w x h x 2 bytes). The old ones,
// own_now bytes, are freed first. Fits when what is free plus what the switch frees covers the
// new frames and still leaves PAL_SWITCH_FLOOR free (a pal switch never restarts, 13 Dec).
#include <stdbool.h>
#include <stddef.h>
#define PAL_SWITCH_FLOOR (300 * 1024)
bool pals_switch_fits(size_t free_now, size_t own_now, int new_w, int new_h);

// Home: how many px a pal moves down so the top of its head is at top_min or lower (under the alert
// badge, 19 Dec 7:28 AM). h: its picture's height (380: a bust on the bottom edge, else centred),
// dy: its own offset, head_y: the head's top row in the picture. 0 when it already clears it.
int pal_push_for(int h, int dy, int head_y, int top_min);
