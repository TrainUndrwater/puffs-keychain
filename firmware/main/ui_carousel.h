// ui_carousel.h: side-by-side full-screen pages, Sonos' way, for every screen that has them (owner, 23 Dec 8:10 AM:
// "this should just follow the same carousel paradigm as the music switcher. So the dragging paradigm should just be a
// standard library used by both things"). The strip follows the finger 1:1 (ui_drag), stretches past the ends
// (gp_rubber), and on letting go the flick is projected, one page a swipe, and Sonos' spring takes it there; the screen
// learns of the new page only when the spring has settled (done), never before. Music and the Gallery use it.
#pragma once
#include "gesture_physics.h"
#include "ui_carousel_logic.h"

#define UI_CAROUSEL_RESPONSE 0.40f   // Sonos' own spring
#define UI_CAROUSEL_DAMPING  0.90f

// the strip's x for a finger at x (pages w px wide, n of them): 1:1 between the ends, stretched past them
float ui_carousel_follow(float x, int n, float w);
// let go at x with v px/ms, from page start: the page it settles on (ui_carousel_page_after of the projected rest)
int ui_carousel_target(float x, float v, int start, int n, float w);
// the spring from x to page; apply(obj, x) every frame, done(obj) once it has settled there (may be NULL)
void ui_carousel_settle(void *obj, gp_apply_cb apply, gp_done_cb done, float x, int page, float w, float v);
