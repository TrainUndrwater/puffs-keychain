// Screens beyond the home critter, and swipe gestures between them.
//
//   home --drag up-->     tray card over the dimmed critter: Camera (soon), Notetaker, Settings
//   home --drag down-->   chat history sheet slides down from the top
//   Both sheets follow the finger, then spring open or shut on release
//   (flick speed or past halfway). Drag back, or tap outside the tray, to close.
//   In chat, only a drag from the bottom grabber (y > 398) closes it; anywhere
//   else scrolls the history.
//   notetaker, settings --swipe down or BOOT--> home
//
// Note-taking also still starts from home with a BOOT tap.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

void nav_init(lv_obj_t *home);
void nav_tick(void);                       // ~10x per second: timer, button state
void nav_home(void);                       // back to the plain home screen
bool nav_on_home(void);                    // home with the tray closed
// Adds one exchange to the chat history (newest at the bottom).
void nav_add_chat(const char *you, const char *claude);
