// Any music by name, from Puffs itself, the Mac on or off: Settings > AI > "Find any music", off until
// switched on. See sonos_find_logic.h for how, and for what is checked before anything may play. Sonos' sign-in comes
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
    FIND_FAILED,      // no answer, no memory, no key: nothing was started
    FIND_UNSURE,      // it was approved, and the answer never came
} find_t;

#if CONFIG_PUFFS_LIVE_VOICE
void sonos_find_init(void);        // the main task, at boot: the switch and the sign-in
void sonos_find_tick(void);        // the main task: saves what changed; asks the Mac for a sign-in when there is none
bool sonos_find_on(void);
void sonos_find_set(bool on);      // the main task or LVGL's (it writes flash)
const char *sonos_find_line(void); // for its row in Settings
// Starts query in the speakers' group. Waits up to wait_ms; call from a task with a PSRAM stack
find_t sonos_find(const char *query, const char *group, int wait_ms);
#else
static inline void sonos_find_init(void) {}
static inline void sonos_find_tick(void) {}
static inline bool sonos_find_on(void) { return false; }
#endif
