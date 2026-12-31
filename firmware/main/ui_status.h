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
#define UI_STATUS_BOTTOM 40   // the strip's bottom edge (y 14 + 26): screens keep their titles below it
// UI v2's pill (the alerts count, the battery) sits lower and taller than the strip: 16 + 30 = 46. An app's first
// line starts below it with a small gap (owner 20 Dec 12:33 PM, a photo: Cameras' "Today" under the pill)
#define UI_PILL_BOTTOM 46
#define UI_CONTENT_TOP (UI_PILL_BOTTOM + 6)   // 52: the first row on a screen with no grab bar
#define UI_SHEET_TOP   66                     // a bottom sheet's title or first row: 12 px under its grab bar (48..54, ui_drag.h)
// Home's status row (the % and the 48 px orange alert badge), 5 px under the strip, and the pal at least
// 5 px under the badge (owner photo, 19 Dec 7:28 AM: "5 pixels of padding above the alert ... and below")
#define UI_HOME_BADGE_D     48
#define UI_HOME_ROW_MID     (UI_STATUS_BOTTOM + 5 + UI_HOME_BADGE_D / 2)          // 69: the badge spans 45..93
#define UI_HOME_PAL_TOP_MIN (UI_HOME_ROW_MID + UI_HOME_BADGE_D / 2 + 5)           // 98: the pal's head starts here or lower
#define UI_STATUS_HOLD_VOICE 1                   // the pal's voice / listening arc at the top edge
#define UI_STATUS_HOLD_NOTE  4                   // a voice note recording: its red pill stands there (vnotes_app.c)
#define UI_STATUS_HOLD_MUSIC 2                   // Music (all its pages): the speaker pill sits at the top (owner, 17 Dec 5:49 PM)
#define UI_STATUS_HOLD_PICK 8                    // choosing what home shows: its Faces | Gallery switch stands there (home_picker.c)
#define UI_STATUS_HOLD_NOW  16                   // Now is up: it has the battery itself (watch.c)
void ui_status_hold(int why, bool on);
void ui_status_time(bool shown);   // Voice chat (beta)'s home face has its own big clock: the strip's time hides
// Voice strip's status pill in place of the strip on every screen (19 Dec): the battery and
// Silent's bell, one glass picture remade on a change. On home (29 Dec) it's empty unless something is live
// (ui_status_logic.h ui_status_home_bar). The alert count left it: it's on the Alerts app
void ui_status_pill(bool on);
void ui_status_home(bool on);   // UI v2 home: the pill bare (no grey) and 5 px higher (owner, 19 Dec 3:57 PM)
// A tap on home's bar (LVGL's task: only set a flag there). what: ui_bar_t (ui_status_logic.h); the bell alone: nothing
void ui_status_home_tap(void (*tap)(int what));
void ui_status_battery_now(int *pct, bool *charging);   // as last told; pct < 0: none
// A drawing on its way (owner, 22 Dec 8:29 AM): the pill says "Drawing" with the purple pencil badge and three dots in
// their place, then goes again
void ui_status_drawing(bool on);
// An install coming in over Wi-Fi (28 Dec, ota.c pull_task): "Updating" as "Drawing" has it (its badge, three dots; no
// sound, no buzz). Any task
void ui_status_updating(bool on);
// Music asked for in a call, outside it (27 Dec: closing Messages seemed to cancel it, and nothing showed it
// didn't): "Starting music in Den…", then "Playing in Den" or a plain error, as "Drawing" is.
// text NULL or "": gone. tap: while set, a tap on the pill calls it (LVGL's task: only set a flag there); NULL: not
// pressable, as always (19 Dec 1:10 PM)
// room: the text is where it plays. Home and the apps say it; Music's bubble doesn't, its speakers are under it
void ui_status_music(const char *text, bool room, void (*tap)(void));
