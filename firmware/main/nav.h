// Screens beyond the home critter, and swipe gestures between them.
//
//   home --swipe up-->    tray over the dimmed critter: Camera (soon), Notetaker, Settings
//   home --swipe down-->  chat history with Claude
//   tray --swipe down-->  closes it
//   chat --swipe up-->    home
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
