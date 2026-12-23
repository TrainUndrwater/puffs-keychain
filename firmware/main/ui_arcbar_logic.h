// ui_arcbar_logic.h: the curved scroll bar's thumb (ui_arcbar.c), pure arithmetic, host-tested.
// Angles are tenths of a degree around 3 o'clock, clockwise (y down): the bar runs -250 (upper right) to +250.
#pragma once
#include <stdbool.h>

#define ARCBAR_SPAN   500   // -25 to +25 degrees (owner spec, 22 Dec 3:42 PM)
#define ARCBAR_MIN    80    // the shortest thumb, 8 degrees (~32 px at r 226), so it stays visible

typedef struct { bool show; int a0, a1; } arcbar_thumb_t;

// top: the list's scroll_y, bottom: its scroll_bottom (either can be negative past an end), view: its height.
// show false when the content fits. The thumb's length is the visible share, at least ARCBAR_MIN; past an end it
// shortens (as iOS), never below ARCBAR_MIN / 2, and stays at that end.
bool arcbar_thumb(int top, int bottom, int view, arcbar_thumb_t *out);
// tenths around 3 o'clock -> LVGL's whole degrees, 0..359
int arcbar_deg(int tenths);
