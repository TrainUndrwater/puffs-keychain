// Music: the Sonos speakers at home, through the Mac bridge (companion/puffs_sonos.py).
//
// An app in the drawer (after Watching), a panel on home like Settings. Three pages
// side by side, dots at the bottom, the page follows the finger left and right:
//   Speakers (left)  -  Now playing (middle, where it opens)  -  Recent (right)
// Up and down are never Music's: a swipe up brings the app drawer over it and a
// swipe down brings the chat, as on every screen (11 Dec). A list that
// is scrolled away from its end scrolls first.
// Waking the keychain while a speaker is playing opens it on Now playing.
// Asking by voice ("pause", "play the dance party playlist in the kitchen") answers
// with a small now-playing card in the chat; a tap on it opens Music.
#pragma once
#include "music_ask_logic.h"
#include <stdbool.h>
#include "lvgl.h"

int music_room_names(char *out, size_t n, int wait_ms);   // the Sonos rooms Puffs knows, "Den|Loft", and how many. None yet: the speakers are asked, for up to wait_ms. Not on LVGL's task
void music_init(void);                 // after Wi-Fi: starts the worker (no polling until needed)
void music_build(lv_obj_t *panel);     // nav: fills the panel, at each opening that finds none (display lock held)
void music_slid(void);         // its slide in is over (nav.c): a talk its card's tap ends, ends now
void music_shown(void);                // nav: the panel is opening (display lock held): Now playing, fresh data
void music_hidden(void);               // nav: the panel went away (display lock held): pictures freed
void music_freed(void);                // nav (apps_free): closed for a while, its panel deleted: forgets all of it (display lock held)
bool music_btn_held(void);             // ... but not while a side button's press that began in Music is still down, or its volume screen up
void music_tick(void);                 // main loop: applies what the worker fetched (takes the display lock)
void music_on_wake(void);              // the screen woke: if a speaker is playing, open Now playing
// the chat's card for a music answer (frame 'F' with "music"): NULL if json isn't one
lv_obj_t *music_card_create(lv_obj_t *parent, const char *json);
bool music_now_playing(char *title, size_t tn, char *room, size_t rn);   // home's Sonos button: playing now? (any task)
bool music_card_json(const char *json);   // is this card JSON a music card?

// Home is Now playing while Sonos plays (11 Dec): Music was opened as home, and
// the screens' idle return leaves it alone.
bool music_is_home(void);
// the idle return with Sonos playing (11 Dec): Music stays up and goes back to Now playing
// instead of closing and opening again (that cost ~560 KB of PSRAM for a moment). Display lock held.
bool music_wants_home(void);   // Music is up and Sonos plays (or Music is home already)
bool music_off_now(void);      // ... but on another page or the Speakers sheet
void music_to_now(void);       // back to Now playing, the Speakers sheet closed
bool music_doze(void);   // the screen dims: with Sonos playing, back to Now playing (true)
// Another app is opening: the art Music kept goes back to PSRAM (Pals needs the room).
void music_drop_pictures(void);
bool music_perf_show(const char *what);   // "musicpage N", "musicvol 1|0" (perf runs; display lock held)
// Asked by voice in a call with the Mac off (live_tools.c; never the LVGL task: it waits, up to VOICE_WAIT_MS).
// action: now, play, pause, next, previous, louder, quieter, volume (value 0-100), cancel ("never mind": what waits). room, query: as said, or "".
// text: what really happened, for GPT to say
void music_voice(const char *action, const char *room, const char *query, int value, char *text, size_t n);
// Rooms asked about first ("Include the Den too?"): action include (yes) or leave_out (no) answers it. ask_first: right before
// a play: what the Mac left out of it ("Den|Loft", or NULL), and their own words in a call Puffs hears itself (or NULL)
void music_ask_first(const char *left, const char *said);
// Their answer to it. own: a yes or no the Mac found in their own words; else it is looked for in said, theirs. A yes only GPT heard lets nobody in
void music_include(bool yes, bool own, const char *said, char *text, size_t n);
bool music_include_open(int within_ms);   // that question waits for its answer, asked no longer ago than this
void music_left_by_hand(void);
// The side buttons while Music is on top (hw_volume.c): HWVOL_EV_UP / DOWN step the Sonos group's volume by
// MUSIC_BTN_STEP within its limit; DONE ends the press, UNDO (the power hold) puts back where it began. Any task.
void music_bench_arm(void);   // the bench build's swipe bench, asked by the Mac ("ok bench")
void music_hw_volume(int ev);   // a pull down took Music away: the pal is home till new music plays
void music_later_tick(void);      // the main task: music asked for in a call, started once it is over (sonos_find.h)
// The latest music asked for by voice, for its card in Messages. One atomic read: any task, no speaker is asked
// (music_ask_t: music_ask_logic.h)
unsigned music_ask_status(music_ask_t *state);   // its number (0: none). Another number: another request
bool music_ask_again(unsigned number);           // a tap on "It didn't start": the same request once more, under its number. false: not that one, or not over
char *music_ask_card(void);           // the main task, in a call: a new request's card for Messages, once (free it), else NULL
const char *music_ask_why(void);      // a plain reason the latest one didn't start, or what it waits for; or ""
void music_ask_zero(char *out, size_t n);   // "Den at 0", "2 of 5 rooms at 0": as it started to play; "": none
void music_ask_song(char *song, size_t sn, char *room, size_t rn, int *more);   // what plays now (LVGL task): "" if it isn't known
void music_ask_open(unsigned number, const char *asked);   // LVGL task: Music; a request still going shows on Now playing till it plays (0: none)
void music_ask_demo(int state);       // the screen test's made-up card: nothing is asked, nothing plays (-1: over)
// That request outlives Messages and the call (27 Dec); its pill on home says how it goes. Any task.
// "Play" said with no music named (30 Dec: it must never start the old queue then): the request that is on its way goes on, or one
// that failed in the last 2 min is tried once more. MUSIC_ON_NONE: neither, so Play is what is loaded. music_ask_lately: it would
typedef enum { MUSIC_ON_NONE, MUSIC_ON_GOING, MUSIC_ON_AGAIN } music_on_t;
music_on_t music_ask_go_on(void);
bool music_play_on(const char *room, const char *said, char *text, size_t n);   // the same in a call, with what to say; false: neither, or they named a room
bool music_ask_lately(void);
bool music_later_cancel(void);    // "never mind", pause, the Mac's drop: true if one waited
bool music_later_waiting(void);   // one waits for the call's end, or runs
// The Now screen's part (now.c, 29 Dec): the display lock held. The lines are what was last heard, nothing is fetched
bool music_now_line(char *title, size_t tn, char *where, size_t wn, uint32_t *art_key, bool *paused);   // what the chosen speakers play, or have paused
bool music_again_line(char *id, size_t in, char *title, size_t tn, char *where, size_t wn, uint32_t *art_key);   // the newest Recent, only while nothing plays
bool music_app_up(void);                       // Music is open
void music_now_refresh(int older_ms);          // asks what plays, if last heard longer ago
void music_now_cover_again(void);
uint16_t *music_now_cover(uint32_t key, int side, uint32_t *col);   // the caller's to free; NULL: not here yet
bool music_again_play(const char *id);                              // sent once; how it went: music_again_result
int music_again_result(void);
bool music_now_press(bool pause);                                      // Now's button: exactly that; false: one more of the same, nothing sent
int music_now_result(void);                                            // 0 not yet, 1 taken, -1 it was refused, or nobody answered
bool music_again_trying(void);                                         // its second try is on
void music_again_why(char *out, size_t n);                             // why it didn't start, in a few words
