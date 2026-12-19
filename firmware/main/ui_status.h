// ui_status.h: the status strip at 12 o'clock on every screen (owner, 17 Dec 2:04 PM, mock-up approved):
// Silent (only when on), Wi-Fi, battery, on a small black pill on lv_layer_top(). Made once at boot;
// redrawn only when what it shows changes. The setters may be called from any task.
#pragma once
#include <stdbool.h>

void ui_status_init(void);                       // once, after the display is up
void ui_status_silent(bool on);
void ui_status_wifi(bool connected);
void ui_status_battery(int pct, bool charging);  // pct < 0: no battery
// hidden while one of these is up (full-screen things it would clash with)
#define UI_STATUS_HOLD_VOICE 1                   // the pal's voice / listening arc at the top edge
#define UI_STATUS_HOLD_MUSIC 2                   // Music (all its pages): the speaker pill sits at the top (owner, 17 Dec 5:49 PM)
void ui_status_hold(int why, bool on);
