// Rows that glide to their new places instead of jumping (the curve: ui_motion_curve.h). LVGL task / display lock held.
// The layout is done once; after that a glide only moves what's there.
#pragma once
#include "lvgl.h"
#include "ui_motion_curve.h"

// ---- a list that keeps its end in view (Messages): it scrolls there on the curve
void ui_glide_watch(lv_obj_t *list, void (*done)(void));   // once, as it's made: remembers where its last row was last drawn
void ui_glide_forget(lv_obj_t *list);          // hidden or shown again: the next change isn't a move
void ui_glide_lift(lv_obj_t *list);            // before working out positions: everything where it really is
void ui_glide_go(lv_obj_t *list, int ms);      // after: from where it was last seen
// the same, but the older rows go to their places at once and only the newest floats up, at most `most` px: each frame
// draws one bubble, not the screen (a live call, where that was 65 ms a frame, 21 Dec)
void ui_glide_go_newest(lv_obj_t *list, int ms, int32_t most);
int32_t ui_glide_off(lv_obj_t *list);          // px it's still away (0: at rest)

// ---- a list whose rows close up around one that left (Alerts, Watching)
void ui_rows_mark(lv_obj_t *list);             // before: where every row is
void ui_rows_go(lv_obj_t *list, lv_obj_t *gone, int ms, const char *name, void (*done)(lv_obj_t *gone));   // after; gone (hidden, still in the list) owns the move
