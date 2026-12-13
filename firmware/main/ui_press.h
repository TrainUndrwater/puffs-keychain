// One press feel for every button (owner, 11 Dec 7:43: shared drag and press code,
// none duplicated per screen): a quick squish in to 86% while held, then a springy
// pop back past full size on release.
#pragma once
#include "lvgl.h"

// The squish by hand, for objects with their own finger code (an alert card that can also be
// dragged): in while pressed, out with the pop; reset puts it at full size at once.
void ui_press_squeeze(lv_obj_t *o, bool in);
void ui_press_reset(lv_obj_t *o);

// The squish, for a button whose own CLICKED handler acts at once.
void ui_press_add(lv_obj_t *o);

// Call before lv_indev_reset(): LVGL 9's reset sends no PRESS_LOST, so the button under the finger
// stayed squished at 86% for good (owner, 11 Dec 12:37: a Speakers card inset, narrower and shorter).
void ui_press_cancel(void);

// The squish, and cb(ud) runs ~220 ms after the tap, once the pop has been seen
// (for buttons whose action removes them: the alert actions, owner 9 Dec).
void ui_press_add_then(lv_obj_t *o, lv_event_cb_t cb, void *ud);

// Called on every press; empty until the board has a buzzer (weak: a board file may define it).
void ui_haptic_tap(void);
