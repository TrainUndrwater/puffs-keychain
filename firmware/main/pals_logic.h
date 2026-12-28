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
#include <stdint.h>
#define PAL_SWITCH_FLOOR (300 * 1024)
bool pals_switch_fits(size_t free_now, size_t own_now, int new_w, int new_h);

// Home: how many px a pal moves down so the top of its head is at top_min or lower (under the alert
// badge, 19 Dec 7:28 AM). h: its picture's height (380: a bust on the bottom edge, else centred),
// dy: its own offset, head_y: the head's top row in the picture. 0 when it already clears it.
int pal_push_for(int h, int dy, int head_y, int top_min);

// Settings' character picture (owner photo, 21 Dec: "Dog is just barely seeing its face"): one rule finds the
// head in any pal's first idle frame (RGB565 on black), so new characters need no numbers of their own.
//  1. ink = max(r,g,b) > 14 (8-bit); the head's top is the first row with at least 6 ink pixels
//  2. in the band top .. top + w/4 (w/2 reached the dog's tail), the leftmost and rightmost columns with at least 6 ink pixels: x0, x1
//  3. d = (x1 - x0 + 1) * 1.20, cx = (x0 + x1) / 2, cy = top - 0.04 d + d / 2 (pixel indices)
// false when the picture has no ink.
#define PAL_HEAD_INK  14
#define PAL_HEAD_MIN  6
#define PAL_HEAD_BG   0x3A5460   // behind the pal, inside the round picture
#define PAL_HEAD_CARD 0x1C1C1E   // outside the circle (alpha 0 there anyway: the card shows through)
typedef struct { float cx, cy, d; int top, x0, x1; } pal_head_t;
bool pal_head_find(const uint16_t *px, int w, int h, pal_head_t *out);
// The round T x T picture of the head: out is T*T RGB565 then T*T alpha (LVGL's RGB565A8, stride T*2).
// The black around the pal (non-ink pixels joined to the frame's border) becomes PAL_HEAD_BG, so eyes and
// noses stay black; so does anything the crop reaches beyond the frame. Outside the circle: alpha 0.
// scratch: w*h bytes, the caller's (PSRAM on the device, freed after). false when there is no ink.
bool pal_head_bake(const uint16_t *px, int w, int h, uint8_t *scratch, int T, uint8_t *out);

// Home's face at boot when the saved one isn't on the card (27 Dec: faces are hidden and replaced
// often): PAL_FALLBACK if it's there, else the first face by name. names: the card's face folders
// that open (a valid idle.bin). Folders starting with '.' or holding a '.' (the uploader's x.new /
// x.old-N) never count. -1 when there's none: the drawn critter, as for a card with no faces.
#define PAL_FALLBACK "ollie"
int pal_fallback_pick(const char *const *names, int n);

// The sheet's kept preview block (27 Dec, nav.c pal_res_take): a face's picture job reads its preview.bin straight
// into it only when the block was taken, nobody owns or fills it, the job is the middle face (dist 0) and the theme
// is dark (light pictures are made from a copy)
bool pals_res_claim(bool have, int owner, bool busy, int dist, bool light);
