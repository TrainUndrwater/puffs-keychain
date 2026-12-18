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

// The squish plus a halo, for an icon-only button (owner, 13 Dec: "not clear when I actually touch
// something"): a light circle behind it, ~1.3x the button, grows in with the squish and fades and
// shrinks back on release, same timing. One halo object is shared (one finger), made on first use
// in the button's parent, right behind the button; it has no children, so no layer.
void ui_press_add_halo(lv_obj_t *o);

// "< Title" at the top of a page (owner, 17 Dec 4:09 PM): chevron and title are one button,
// UI_BACK_H tall, 16 px more to tap on every side, with the halo (a pill, it's wide) while pressed.
// Centred in header; cb(ud) on a tap. Every page with a back title uses this.
#define UI_BACK_H 64
lv_obj_t *ui_back_button(lv_obj_t *header, const lv_font_t *font, uint32_t rgb, const char *title,
                         lv_event_cb_t cb, void *ud, lv_obj_t **title_out);

// Called on every press; empty until the board has a buzzer (weak: a board file may define it).
void ui_haptic_tap(void);
// A control that plays its own haptic (the drawer's Silent pill: Silent on/off) gets no tap Click.
#define UI_PRESS_OWN_HAPTIC LV_OBJ_FLAG_USER_1
void ui_press_own_haptic(lv_obj_t *o);
// only the tap Click, no squish: full-width Settings rows, which the touch-wide hook skips (>= 440 px)
void ui_press_click(lv_obj_t *o);
