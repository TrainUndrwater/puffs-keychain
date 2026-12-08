// Screens beyond the home critter, and swipe gestures between them.
//
//   home --drag up-->     tray card over the dimmed critter: Camera (soon), Notetaker, Settings
//   home --drag down-->   chat sheet slides down from the top (from anywhere,
//                         mid-screen included): bubbles above, the critter
//                         shrunk to the bottom. During a quick ask the reply
//                         types itself out there as it's spoken.
//   Both sheets follow the finger, then spring open or shut on release
//   (flick speed or past halfway). Drag back, or tap outside the tray, to close.
//   In chat, only a drag from the small critter at the bottom (y > 346) closes it; anywhere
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
// Back to home but leave the chat open if it is (asking from the chat view).
void nav_close_extras(void);
// Adds one exchange to the chat history (newest at the bottom).
void nav_add_chat(const char *you, const char *claude);
// Live chat while a quick ask plays out (safe from any task):
//   listen:  you started talking; your bubble appears
//   partial: rough caption of what you've said so far
//   heard:   the Mac's transcript; the pal's bubble appears with "..."
//   say:     one spoken sentence and how long its audio lasts; it types out
//            a few words at a time over that long, in step with the voice
//   end:     the whole answer (fills in anything not streamed), or NULL
void nav_chat_listen(void);
void nav_chat_partial(const char *text);
void nav_chat_heard(const char *you);
void nav_chat_say(const char *sentence, int ms);
void nav_chat_end(const char *you, const char *claude);
