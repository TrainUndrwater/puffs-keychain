// ui_pager.h: side-by-side full-screen pages, as Sonos has them (20 Dec: Cameras: a slide, small and long page icons, one component shared with Music).
// The strip follows the finger 1:1, a flick or half a page turns it on the shared spring, the
// ends stretch; the page you're on is a long white dot. Display lock held for every call.
#pragma once
#include <stdbool.h>
#include "lvgl.h"
#include "ui_drag.h"

#define UI_PAGER_MAX 6
#define UI_PAGER_W   466
#define UI_DOT_W     7      // the other pages: small, 40 %
#define UI_DOT_LONG  18     // the one you're on: long, solid
#define UI_DOTS_Y    428
#define UI_DOTS_FADE 410    // the pages fade to black from here...
#define UI_DOTS_FOOT 424    // ...to here, where they end: the dots have black under them (31 Dec: they lay on a row's words)

typedef struct {
    int n, cur;
    float off;                       // the strip's x, px
    lv_obj_t *strip, *page[UI_PAGER_MAX], *dots;
    void (*changed)(int page);       // may be NULL
    int mode, start;                 // the finger: 0 up, 1 deciding, 2 ours, -1 not ours
    float off0;
    lv_point_t p0;
    ui_drag_t g;
    lv_timer_t *tick;                // made once, kept
} ui_pager_t;

lv_obj_t *ui_dots_create(lv_obj_t *parent, int n);   // the dots alone (Sonos keeps its own strip)
void ui_dots_set(lv_obj_t *dots, int cur);
void ui_pager_create(ui_pager_t *pg, lv_obj_t *parent, int n, void (*changed)(int page));   // pg outlives parent
void ui_pager_gone(ui_pager_t *pg);   // its parent was deleted: nothing of it is touched till it is created again
void ui_pager_go(ui_pager_t *pg, int page, bool slide);   // not sliding (an app opening or closing): the finger is let go too
bool ui_pager_dragging(void);   // a pager has the finger: the pull down that closes apps leaves it alone (nav.c)
