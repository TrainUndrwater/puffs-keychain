// One drag feel for every screen (11 Dec): the thing follows the finger
// 1:1, and on letting go a flick is projected (gesture_physics.c, iOS-style), so a
// fast fling counts as much as a long drag: past half the page it goes on, under
// half it springs back.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "gesture_physics.h"
#include "drag_logic.h"

typedef struct {
    gp_tracker_t tr;
    int32_t p0, d;   // where the finger went down, and how far it has moved since
} ui_drag_t;

bool ui_finger_down(void);   // a finger (or a made-up one) is on the glass; display lock held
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

// Edge swipes (an option a screen opts into; Music first, 11 Dec): a vertical
// swipe that starts within edge_px of the top (-1) or bottom (+1) edge belongs to the
// sheets (top: chat, bottom: drawer) even over a list scrolled mid-way; 0 elsewhere,
// where the list scrolls first. UI_DRAG_EDGE_PX is the usual edge.
#define UI_DRAG_EDGE_PX 40
int ui_drag_edge(int32_t start_y, int32_t screen_h, int32_t edge_px);

// A scrolling list with the shared rubber band past its ends (drag_logic.h: drag_rubber,
// drag_rubber_back). Inside the list it scrolls 1:1 with LVGL's momentum, as before.
#include "lvgl.h"
void ui_scroll_rubber(lv_obj_t *list);
// A list's title, which scrolls with it: gone before it reaches the grab bar, whole again on the way back (31 Dec: the bar cut through
// its letters). o: the label, or the row it is centred in. In a list with ui_scroll_rubber, among its first children or its page's
void ui_sheet_title(lv_obj_t *o);
// Follow the finger, for a full-screen page (17 Dec: one library for every page):
// the rubber band past its ends when it scrolls, and when it all fits on the screen (nothing to
// scroll, so LVGL gives it no elastic) the page itself stretches with an up-or-down drag on the same
// band and springs back. Sideways drags are left to the page's swipes.
void ui_page_follow(lv_obj_t *page);
// ...and swipe back: a drag to the right moves the page with the finger, the page it goes back to
// following underneath from -30 %; let go past 35 % (or flicked) and commit() runs, else it springs
// home and cancel() runs. can(): is there a page to go back to now; under(): show that page, at rest,
// behind this one, and return it (it is moved, then put back at 0). back must outlive the page.
typedef struct {
    bool (*can)(void);
    lv_obj_t *(*under)(void);
    void (*commit)(void);
    void (*cancel)(void);
    bool clear;        // the page is see-through (over a backdrop): it isn't made black while it moves,
                       // and under() is a clipping box (no layout of its own) narrowed to the page's left
    bool no_stretch;   // the page lifts or stretches its own way: no stretch from here
} ui_back_t;
void ui_page_follow_back(lv_obj_t *page, const ui_back_t *back);
// A control that keeps its own press (doesn't bubble), such as the back button: a drag that starts
// on it still reaches its page, so it swipes back and stretches the same; a tap stays its own.
void ui_page_follow_hand_up(lv_obj_t *o);

// A full-screen list's swipe-up-to-close strip (17 Dec: the lists stopped at 392 px and left
// the bottom of the round screen black). The list now runs to the bottom edge, under this transparent
// strip; a press on the strip goes up to the panel, whose own drag closes it, as before.
#define UI_CLOSE_STRIP_Y (466 - CLOSE_EDGE_PX)   // just the edge band (19 Dec): above it the list scrolls
lv_obj_t *ui_close_strip(lv_obj_t *panel);
// A control that takes up-and-down drags itself (the Haptics feel pad): a pull down that starts on it never closes
// its app (nav.c pull_down_tick)
#define UI_DRAG_OWN_VERTICAL LV_OBJ_FLAG_USER_3

// The grab bar: the ONE bar on every bottom sheet (an app, Messages, the drawer, Watching), at its top. The drawer's
// own larger, whiter bar's look and place (20 Dec: two bars there, the larger, whiter one was picked;
// no sheet draws one of its own, and none sits at a bottom edge any more). Made once per sheet, moves with it, floats
// over a scrolling list, takes no touches (the sheet's pull has them). Cheap on every open: one pass over the children.
#define UI_SHEET_GRAB_W   120
#define UI_SHEET_GRAB_H   6
#define UI_SHEET_GRAB_Y   48       // under the status pill (16..46)
#define UI_SHEET_GRAB_BOTTOM (466 - UI_SHEET_GRAB_Y - UI_SHEET_GRAB_H)   // 412: a top sheet's (Alerts, the camera player), the same bar mirrored (20 Dec)
#define UI_SHEET_GRAB_RGB 0xA8A8AD
void ui_sheet_grabber(lv_obj_t *sheet, int y);   // y < 0: none
