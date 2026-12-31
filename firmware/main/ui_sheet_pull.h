// ui_sheet_pull.h: one sheet that leaves with the finger, either way (owner 20 Dec 6:16 PM: "maybe there's a single
// library for this swipe up ... for the alerts and the video playing experiences"). A top sheet (Alerts, the camera
// player) is pushed up, a bottom sheet (Watching) pulled down: 1:1 from where the finger landed; let go past 1/frac of
// the screen, or flicked past it, and it goes, else it springs back. Read from the pointer every 10 ms, so a list or a
// button under the finger needn't pass the drag on. Its bar is ui_sheet_grabber (ui_drag.h), at the matching edge.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

#define UI_SHEET_UP   (-1)
#define UI_SHEET_DOWN 1
#define UI_SHEET_RESPONSE 0.40f   // the spring everything leaves and comes back on
#define UI_SHEET_DAMPING  0.90f
typedef struct {
    int dir, frac;
    bool (*can)(lv_point_t down);       // the finger landed here: is this sheet's drag allowed (its list at its end)?
    void (*begin)(void);                // it's ours: no press, no click, no scroll under it from here
    void (*move)(int32_t y);            // the sheet's offset, px: never past its resting place
    void (*end)(bool gone, float v);    // let go. v: px/ms, + = down
    int slack;                          // px a finger may wander before it's a drag, 8 at least; the sheet moves from there on
} ui_sheet_pull_t;
void ui_sheet_pull_add(const ui_sheet_pull_t *s);   // once per sheet, display lock held; s stays
