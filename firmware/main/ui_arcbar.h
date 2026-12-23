// ui_arcbar.h: the curved scroll bar (owner, 22 Dec 3:42 PM): one helper for Messages, Alerts and Settings, in
// place of LVGL's straight bar. An arc along the round glass's right edge, centre 233,233, radius 226, 7 px, round
// ends, -25 to +25 degrees around 3 o'clock. The track is white at 26%, the thumb solid white (black in light mode).
// It shows only while a finger scrolls (and its glide), then fades; never when the content fits. The thumb's length
// is the visible share. It never takes a touch, and only its own strip is redrawn for it.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

// list: a vertical scroller, 466 x 466 at its parent's 0,0 (the bar is its sibling, made after it). Once per list.
void ui_arcbar_attach(lv_obj_t *list);
void ui_arcbar_set_light(lv_obj_t *list, bool light);   // black on a light page
void ui_arcbar_flash(lv_obj_t *list);
void ui_arcbar_enable(bool on);   // the screen pass's A/B (scroll fps with it off, then on); on by default                   // shown now, then the fade (as iOS's flash; tests)
