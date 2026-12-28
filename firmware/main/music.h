// Music: the Sonos speakers at home, through the Mac bridge (companion/puffs_sonos.py).
//
// An app in the drawer (after Watching), a panel on home like Settings. Three pages
// side by side, dots at the bottom, the page follows the finger left and right:
//   Speakers (left)  -  Now playing (middle, where it opens)  -  Recent (right)
// Up and down are never Music's: a swipe up brings the app drawer over it and a
// swipe down brings the chat, as on every screen (owner, 11 Dec 7:35). A list that
// is scrolled away from its end scrolls first.
// Waking the keychain while a speaker is playing opens it on Now playing.
// Asking by voice ("pause", "play the dance party playlist in the kitchen") answers
// with a small now-playing card in the chat; a tap on it opens Music.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

void music_init(void);                 // after Wi-Fi: starts the worker (no polling until needed)
void music_build(lv_obj_t *panel);     // nav: fills the panel once (display lock held)
void music_shown(void);                // nav: the panel is opening (display lock held): Now playing, fresh data
void music_hidden(void);               // nav: the panel went away (display lock held): pictures freed
void music_tick(void);                 // main loop: applies what the worker fetched (takes the display lock)
void music_on_wake(void);              // the screen woke: if a speaker is playing, open Now playing
// the chat's card for a music answer (frame 'F' with "music"): NULL if json isn't one
lv_obj_t *music_card_create(lv_obj_t *parent, const char *json);
bool music_now_playing(char *title, size_t tn, char *room, size_t rn);   // the Watch face: playing now? (any task)
bool music_card_json(const char *json);   // is this card JSON a music card?

// Home is Now playing while Sonos plays (owner, 11 Dec 11:26): Music was opened as home, and
// the screens' idle return leaves it alone.
bool music_is_home(void);
// the idle return with Sonos playing (11 Dec 1:29): Music stays up and goes back to Now playing
// instead of closing and opening again (that cost ~560 KB of PSRAM for a moment). Display lock held.
bool music_wants_home(void);   // Music is up and Sonos plays (or Music is home already)
bool music_off_now(void);      // ... but on another page or the Volume panel
void music_to_now(void);       // back to Now playing, the Volume panel closed
bool music_doze(void);   // the screen dims: with Sonos playing, back to Now playing (true)
// Another app is opening: the art Music kept goes back to PSRAM (Pals needs the room).
void music_drop_pictures(void);
bool music_perf_show(const char *what);   // "musicpage N", "musicvol 1|0" (perf runs; display lock held)
// Asked by voice in a call with the Mac off (live_tools.c; never the LVGL task: it waits, up to VOICE_WAIT_MS).
// action: now, play, pause, next, previous, louder, quieter, volume (value 0-100), cancel ("never mind": what waits). room, query: as said, or "".
// text: what really happened, for GPT to say
void music_voice(const char *action, const char *room, const char *query, int value, char *text, size_t n);
void music_left_by_hand(void);
// The side buttons while Music is on top (hw_volume.c): HWVOL_EV_UP / DOWN step the Sonos group's volume by
// MUSIC_BTN_STEP within its limit; DONE ends the press, UNDO (the power hold) puts back where it began. Any task.
void music_bench_arm(void);   // the bench build's swipe bench, asked by the Mac ("ok bench")
void music_hw_volume(int ev);   // a pull down took Music away: the pal is home till new music plays
void music_later_tick(void);      // the main task: music asked for in a call, started once it is over (sonos_find.h)
// That request outlives Messages and the call (27 Dec); its pill on home says how it goes. Any task.
bool music_later_cancel(void);    // "never mind", pause, the Mac's drop: true if one waited
bool music_later_waiting(void);   // one waits for the call's end, or runs
