// Now's page scrolls (30 Dec): the cards at rest, and brightness out of sight under the glass, brought in by a swipe
// up. What moves is each card's finished picture, taken as the scroll begins and gone as it lands. Touches: the scroll comes first,
// let go partway it settles on the nearer end; only a new swipe up that starts at the end closes Now (watch.c now_can).
// LVGL task, display lock held.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

// This page scrolls `full` px, from `at_end` or its top. bright: its last cell, `own` its place on the page. still: whatever moves on
// the page stops, before its pictures. bright_at: brightness goes to y on the glass
void now_scroll_page(lv_obj_t *page, lv_obj_t *bright, int own, int full, bool at_end, void (*still)(void), void (*bright_at)(int y));
void now_scroll_settle(void);        // Now is about to leave: its real cards back, at rest where they are
void now_scroll_hold(bool on);       // the slider has the finger: no scroll till it lifts
bool now_scrolls(void);              // there's more than what shows
bool now_scroll_end(void);           // at rest at its end, or it all shows: a swipe up from here closes
bool now_scroll_moving(void);        // under the finger or settling, or it was a moment ago: a touch now only stops it
int now_scroll_pics(void);        // how many cards' pictures are held: 0 at rest, always (tests)
