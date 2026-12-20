// The Watch home screen (owner approved 18 Dec 2026 8:37 PM, "Build it"; spec in the build kit,
// playground "Puffs Watch home screen"): a second home layout, Settings > Appearance > Home screen,
// Pals (today's home, unchanged) or Watch. The Watch face is the pal blurred once into a picture,
// the date on the left, a big Oswald clock on the right and a Smart Stack of cards under them
// (alerts newest first, then weather, then now playing). Drag the stack up or down to flip cards;
// tap one to open it. Everything else on home works as on Pals.
//
// Kept cheap on purpose (owner: "ensure performs well"): the pal doesn't play behind it, the
// backdrop is made once per pal and kept, nothing redraws between minutes, the minute repaints
// only the clock's box, and each card is drawn once into a picture that is only moved while the
// stack is dragged.
#pragma once
#include <stdbool.h>

void home_watch_init(void);            // nav_init, display lock held: the face, hidden, and the saved choice
bool home_watch_on(void);              // the Home screen choice is Watch
void home_watch_set(bool watch);       // saved in NVS ("home_layout"), applied at once (display lock held)
// main loop, ~10x a second (takes the display lock): pal_busy = the pal is needed on home now
// (listening, thinking, speaking, a reply or a note on home): the face steps aside for it
void home_watch_tick(bool pal_busy);
bool home_watch_shown(void);           // the face is up on home (the orange badge is not drawn)
void home_watch_weather(const char *json);   // a weather card was shown in the chat: the stack's Weather card
bool home_watch_show(const char *what);      // /api/show "watchdrag": the stack flipped by itself, frames logged
void home_watch_release(bool on);          // the camera player covers everything: backdrop and card pictures let go (on), made again (off); display lock held
