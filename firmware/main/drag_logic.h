// Pure decisions for a let-go drag (no LVGL), shared by ui_drag and tested on the host.
#pragma once
#include <stdbool.h>
// A sheet with a position of its own, 0 = closed, d = open: the finger took it from start to
// pos and let go at v (px/ms, + = toward open). Ends open? A drag that moved it a quarter of
// the way or more completes in that direction unless the flick at the end goes back the other
// way; a shorter one goes by where the flick would come to rest (past half: open).
bool drag_settle_open(float start, float pos, float v_px_ms, float d);

// Messages' swipe-to-home (watch.c): does a touch starting at y take it? Only from the home
// bar's strip (y >= DRAG_HOME_STRIP_Y, the strip the list never gets touches from), or when a
// list is already at its end (scroll_bottom <= 2), so an upward drag can't scroll it further.
#define DRAG_HOME_STRIP_Y 400
bool watch_swipe_ours(bool list, int scroll_bottom, int y);

// Lists past their end (owner, 16 Dec 8:25 PM, "quick and rubbery"; card 9:08 PM): past the end the
// list follows the finger at about half speed, stiffening (drag_rubber: d * (1 - 1/(x*0.55/d + 1)),
// d = DRAG_RUBBER_D), and on letting go it springs back most of the way in ~120 ms, then eases the
// rest (drag_rubber_back: 0..1 over DRAG_RUBBER_BACK_MS, ~80 % by 120 ms).
#define DRAG_RUBBER_D       120.0f
#define DRAG_RUBBER_BACK_MS 370
float drag_rubber(float x);        // px shown for x px of finger past the end (x >= 0)
float drag_rubber_raw(float shown);   // the inverse: finger px for px shown
float drag_rubber_back(float t);   // t 0..1 -> 0..1, fast out, slow in
