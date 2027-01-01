// GPT calls while the Mac is off (21 Dec). Puffs keeps the Mac's "kit" (its OpenAI key and the
// call's settings, from the Mac's GET /live/kit, sealed and at home only) in NVS, fetched at boot once the Mac
// answers, every hour, and after each call through the Mac. 410 erases it; no answer keeps it. Of the calls
// made with it only the month's sum of money goes back to the Mac (31 Dec, month_logic.h). The key is never logged.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "forecast_logic.h"
#include "sdkconfig.h"

#if CONFIG_PUFFS_LIVE_VOICE
void live_kit_init(void);    // the main task, at boot: reads what NVS holds
void live_kit_start(void);   // the fetch task (stack in PSRAM, so it never writes flash itself)
void live_kit_tick(void);    // the main task: saves or erases what changed
void live_kit_nudge(void);   // fetch soon (after a call through the Mac)
bool live_kit_have(void);
bool live_own_on(void);          // every talk Puffs' own way, the Mac on or not. Off unless switched on: /api/show "ownway 1", "ownway 0"
void live_own_set(bool on);      // any task
// For one call: the key and the settings into the caller's buffers (PSRAM; zero them after). false: none
bool live_kit_take(char *key, size_t kn, char *session, size_t sn, int *most_ms);
// The key alone (a drawing, draw.c): into the caller's PSRAM buffer, zeroed by the caller after. false: none
bool live_kit_key(char *key, size_t kn);
// Home, for the forecast Puffs fetches itself (live_tools.c): the Mac's rough location, two decimals. false: not told yet
bool live_kit_place(wx_place_t *out);
#else
static inline void live_kit_init(void) {}
static inline void live_kit_start(void) {}
static inline void live_kit_tick(void) {}
static inline void live_kit_nudge(void) {}
static inline bool live_kit_key(char *key, size_t kn) { (void)key; (void)kn; return false; }
#endif
