// One drag feel for every screen (owner, 11 Dec 7:43): the thing follows the finger
// 1:1, and on letting go a flick is projected (gesture_physics.c, iOS-style), so a
// fast fling counts as much as a long drag: past half the page it goes on, under
// half it springs back.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "gesture_physics.h"

typedef struct {
    gp_tracker_t tr;
    int32_t p0, d;   // where the finger went down, and how far it has moved since
} ui_drag_t;

void ui_drag_begin(ui_drag_t *g, int32_t pos);
int32_t ui_drag_move(ui_drag_t *g, int32_t pos);   // the distance from the start; follow it 1:1

// On letting go: +1 or -1 (the direction it travels) when the projected rest is past
// half of page, else 0 (spring back). A move under min_px is a tap, never a page turn.
int ui_drag_release(ui_drag_t *g, int32_t pos, int32_t page, int32_t min_px);
float ui_drag_rest(const ui_drag_t *g);   // where the flick would come to rest (for logs)
float ui_drag_velocity(const ui_drag_t *g);   // px/ms, + = toward larger positions

// For things with a position of their own (a sheet that's half open): does a flick
// at v px/ms from pos come to rest past half of d? The same rule as ui_drag_release.
bool ui_drag_past_half(float pos, float v_px_ms, float d);
// A sheet the finger moved from start to pos: a quarter of d completes it (drag_logic.h).
bool ui_drag_settle_open(float start, float pos, float v_px_ms, float d);
float ui_drag_project(float pos, float v_px_ms);   // where a flick from pos comes to rest (paged strips)

// Edge swipes (an option a screen opts into; Music first, owner 11 Dec 8:37): a vertical
// swipe that starts within edge_px of the top (-1) or bottom (+1) edge belongs to the
// sheets (top: chat, bottom: drawer) even over a list scrolled mid-way; 0 elsewhere,
// where the list scrolls first. UI_DRAG_EDGE_PX is the usual edge.
#define UI_DRAG_EDGE_PX 40
int ui_drag_edge(int32_t start_y, int32_t screen_h, int32_t edge_px);

// A scrolling list with the shared rubber band past its ends (drag_logic.h: drag_rubber,
// drag_rubber_back). Inside the list it scrolls 1:1 with LVGL's momentum, as before.
#include "lvgl.h"
void ui_scroll_rubber(lv_obj_t *list);
