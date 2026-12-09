// Screens beyond the home critter, and swipe gestures between them.
//
//   home --drag up-->     tray card over the dimmed critter: Notetaker, Settings
//   home --drag down-->   chat sheet slides down from the top (from anywhere,
//                         mid-screen included): opens on the newest exchange,
//                         drag down to scroll back through older ones; the
//                         critter shrinks to the bottom. During a quick ask the
//                         reply types itself out there as it's spoken.
//   Both sheets follow the finger, then spring open or shut on release
//   (flick speed or past halfway).
//   Close chat: swipe up (at the newest message) or drag up from the small
//   critter. Close the tray: swipe down or tap outside it.
//   notetaker, settings --swipe down--> home
//
// BOOT has one job: hold it to talk (walkie-talkie). Notes start only from
// the tray: Notetaker, then Start. A BOOT tap stops a recording note.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

void nav_init(lv_obj_t *home);
void nav_tick(void);                       // ~10x per second: timer, button state
void nav_home(void);
void nav_show_notetaker(void);            // the one "a note is recording" view                       // back to the plain home screen
bool nav_on_home(void);
bool nav_panel_open(void);                 // an app, the chat or the Apps page is up                    // home with the tray closed
// Back to home but leave the chat open if it is (asking from the chat view).
void nav_close_extras(void);
// A short note at the bottom of any screen (white on a grey pill), gone after ~2.5 s.
void nav_toast(const char *text);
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
