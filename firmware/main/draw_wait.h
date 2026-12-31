// draw_wait.h: a drawing's waiting bubble (29 Dec): tiles fill the bubble as the drawing gets closer, a pencil scribbles in its badge the whole time.
//
// Speed: one widget draws it all. A step of the pencil redraws the badge (68 x 68) and the one or two tiles easing in, the
// bar (about ten steps a second) only the few px it grew by, never the bubble; nothing moves while Messages is off the glass or itself moving. The curves are draw_wait_logic.c's.
// Its own fps line goes to battery.log when it ends ("drawing wait: N fps ...": only the time it was in view; and how far
// the bar went, and whether it ever went back).
#pragma once
#include "lvgl.h"

// w x h at the parent's top left, corners r (the bubble's own). seen: true while it can be watched (LVGL task)
lv_obj_t *draw_wait_make(lv_obj_t *parent, int w, int h, int r, bool (*seen)(void));
void draw_wait_place(lv_obj_t *o, int badge_y, int bar_y);   // the badge's top (centred across) and the bar's
void draw_wait_progress(lv_obj_t *o, int permille);    // how far, the tiles and the bar; 0 starts it over (a drawing tried again)
void draw_wait_stop(lv_obj_t *o);                      // the wait is over (the caller hides it): its fps line, its timer rests
