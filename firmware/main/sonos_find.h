// Any music by name, from Puffs itself, the Mac on or off: Settings > AI > "Find any music", on unless
// switched off. See sonos_find_logic.h for how, and for what is checked before anything may play. Sonos' sign-in comes
// once from the Mac (companion/puffs_sonos_signin.py, sealed, at home only) and is then Puffs' own, in NVS, unencrypted
// like the rest of it. Never in a log line: the request, a room, an id or a token.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdkconfig.h"

typedef enum {
    FIND_STARTED,     // Sonos took it (the speaker says whether it plays)
    FIND_NOT_FOUND,   // Sonos has nothing like it, or it couldn't be started: nothing changed
    FIND_NO_SIGNIN, FIND_SIGNIN_ENDED,
    FIND_FAILED,      // no answer, no key: nothing was started
    FIND_UNSURE,      // it was approved, and the answer never came
    FIND_IN_CALL,     // a call is on: nothing was started, and nothing is asked before it ends
    FIND_NO_MEMORY,   // too little to ask with: nothing was started
    FIND_DROPPED,     // the last look said no: found, and not started
    FIND_DIDNT,       // Sonos found it and couldn't start it (its group had changed, say): nothing changed
} find_t;
#define FIND_ROOM_MAX  128  // "everywhere but the Den and the Loft", as said
#define FIND_QUERY_MAX 80

#if CONFIG_PUFFS_LIVE_VOICE
unsigned sonos_find_title(void);   // the latest order: the title that Sonos says it started (sf_name); 0: it didn't say
void sonos_find_init(void);        // the main task, at boot: the switch and the sign-in
void sonos_find_tick(void);        // the main task: saves what changed; asks the Mac for a sign-in when there is none
bool sonos_find_on(void);
bool sonos_find_busy(void);     // a search is running (sonos_find)
void sonos_find_set(bool on);      // the main task or LVGL's (it writes flash)
const char *sonos_find_line(void); // for its row in Settings
// Starts query in the speakers' group. Waits up to wait_ms; call from a task with a PSRAM stack
find_t sonos_find(const char *query, const char *group, int wait_ms);
// The same, and still_ok is asked at the last moment, with the music found and nothing started yet
find_t sonos_find_if(const char *query, const char *group, int wait_ms, bool (*still_ok)(void));
// Asked for in a call, it waits here for the call's end. The latest one counts; kept in memory only
void sonos_find_later(const char *room, const char *query);
bool sonos_find_later_on(void);    // one waits
// Looked for already while the call goes on, for that group (its number as it is now), and nothing is started: sonos_find takes it from there
// if words and group are still the same. Only with memory to spare (a call by way of the Mac; one that Puffs carries itself leaves 7 to 11 KB)
void sonos_find_early(const char *group);
void sonos_find_early_set(bool on);   // kept; the Mac's "searchtalk 1" or "searchtalk 0" (nav.c)
bool sonos_find_later_drop(void);  // true: one was waiting
bool sonos_find_later_due(char *room, char *query);   // the main task, each pass: true once, when it is time (FIND_ROOM_MAX, FIND_QUERY_MAX)
#else
static inline unsigned sonos_find_title(void) { return 0; }
static inline void sonos_find_init(void) {}
static inline void sonos_find_tick(void) {}
static inline bool sonos_find_on(void) { return false; }
static inline bool sonos_find_busy(void) { return false; }
#endif
