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
