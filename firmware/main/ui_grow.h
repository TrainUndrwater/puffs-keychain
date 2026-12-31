// ui_grow.h: what a finger rests on grows where it is, all of it: its round corners, its picture and its words together
// (30 Dec). One
// spring for everything that grows in place. LVGL task, display lock held.
#pragma once
#include "gesture_physics.h"
#include "lvgl.h"

// The spring itself, for what draws its own growing (Music's button)
void ui_grow_spring(void *obj, gp_apply_cb apply, gp_done_cb done, float from, float to);

// A cell with corners of its own (its radius style): one picture of it, taken now, drawn larger over it till it is let go.
// A see-through cell brings the page behind it along. Not enough memory, or no room on the glass: it stays as it is, never square. One at a time (one finger)
void ui_grow_press(lv_obj_t *cell);
void ui_grow_look(lv_obj_t *cell);   // it changed while it was grown: its picture again, at the size it has now
void ui_grow_give(float size);   // a push (press_force.h): this much of its larger size, never under its own
void ui_grow_release(void);   // back, then the picture goes
void ui_grow_drop(void);      // gone at once (the page is about to move)
bool ui_grow_up(void);
