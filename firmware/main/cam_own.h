#pragma once
// The Cameras app without the Mac (31 Dec). Puffs keeps today's events (STORAGE_ROOT/puffs/cam_today, the words only) as they come, from
// Google itself (nest.c), from the Mac's alerts (watch.c) and from the Mac's own list, each once: both sides have the same id for one.
// The mutes and the pause are Puffs' own, in its flash ("cam_mute"): set here at once, obeyed by nest.c, told to the Mac
// (POST /camera/mutes); the Mac says its own in each check-in ("mutes") and the newest change stands. Names, lines and keys are never logged.
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
#include "cam_own_logic.h"

void cam_own_init(void);                       // watch_init (flash is read: a task with an internal stack)
bool cam_own_saving(void);                     // a mute isn't in flash yet
void cam_own_save(void);                       // the main task (a stack in PSRAM can't write flash)
void cam_own_tick(char *buf, int cap, bool quiet);   // watch.c's worker, between its jobs: the card, and what the Mac is to be told or asked. quiet: nothing asked

// ---- the list (any task)
void cam_own_seen(const char *id, const char *where, const char *line, int64_t at, bool own);   // own: Puffs heard it itself
void cam_own_drop(const char *id);             // its own, taken back
bool cam_own_mac(const char *json);            // the Mac's answer to GET /camera/app. false: not one
typedef struct {
    co_list_t l;                               // today's
    int muted[CO_CAMS], paused;                // minutes, as shown
    bool any, old;                             // something is known; old: the Mac gave its cameras no keys (an older bridge), so the mutes are its own
} cam_own_view_t;
void cam_own_view(cam_own_view_t *v);

// ---- the mutes (any task)
bool cam_own_mute(const char *key, int minutes);   // co_mute's
bool cam_own_quiet(const char *key);               // that camera is muted, or all of them
bool cam_own_full(void);                           // the app's "Full screen alerts" (and its quiet hours), as the Mac goes by them; the Mac never heard: on
void cam_own_mac_mutes(const cJSON *mutes);        // from a check-in; not an object: an older bridge, nothing changes
