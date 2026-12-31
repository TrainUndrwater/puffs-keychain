// ui_status_logic.h: the status strip's pure maths (host-tested), no LVGL.
#pragma once
#include <stdbool.h>

#define UI_STATUS_LOW_PCT 20   // at or under this, on battery: red, with the percent shown

// The battery as the strip draws it: the level in steps of 5 (so a reading that wobbles by 1 % redraws
// nothing), plus the low and charging states. Equal keys = nothing to redraw. pct < 0: no battery.
typedef struct { int fill5; bool low, charging, known; } ui_status_batt_t;
ui_status_batt_t ui_status_batt(int pct, bool charging);
bool ui_status_batt_same(ui_status_batt_t a, ui_status_batt_t b);
int ui_status_fill_px(ui_status_batt_t b, int inner_w);   // the fill bar's width inside the outline

// How wide the pill at the top may be, and what it leaves out to fit (29 Dec: music's words ran off the
// round glass). The one rule for every text: its box's upper corners lie inside the glass.
int ui_status_max_w(int d, int y);   // a glass d px across, the box's top at y
typedef struct { int head, bolt; bool dots, bell, batt; } ui_status_parts_t;   // head: the badge's or the dot's width; bolt: 0 none
typedef struct { char text[64]; int w, pad, gap, div; bool dots, bell; } ui_status_fit_t;   // div: its margin, -1: no divider
// text: what to say, shorter ways to say it after each '\n'. In this order: closer together, a shorter way, no divider,
// still dots, no bell; and last the text cut after a whole word. Never without the battery
void ui_status_fit(const char *text, ui_status_parts_t p, int max, int (*text_w)(const char *), ui_status_fit_t *out);
// What the bar shows on home (29 Dec: empty unless something is live), one thing at a time, in this order. Every
// other app keeps the battery beside "Updating", "Drawing" or music's words
typedef enum { UI_BAR_NOTHING, UI_BAR_UPDATING, UI_BAR_DRAWING, UI_BAR_MUSIC, UI_BAR_LOW } ui_bar_t;
ui_bar_t ui_status_home_bar(bool updating, bool drawing, bool music, bool low);
#define UI_STATUS_DOTS_W 18
#define UI_STATUS_BELL_W 20
#define UI_STATUS_BATT_W 31
