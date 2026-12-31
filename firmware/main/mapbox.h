// mapbox.h: the map and the drive time on the calendar card, asked for from Mapbox by Puffs itself (maps_logic.h; 30 Dec 8:58 AM).
// Made ahead for the one event Now shows, on a quiet Puffs, one connection at a time; the map lies on the card till the event is over.
// No token, no answer or its limit: the card is as it was, words only, at once.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "event_logic.h"
#include "sdkconfig.h"

#if CONFIG_PUFFS_LIVE_VOICE
void mapbox_init(void);
void mapbox_tick(void);                                     // the main loop: the token's flash, and a look when one is due
bool mapbox_on(void);                                       // a look is on its way (mycal.c waits for it)
void mapbox_more(const now_event_t *e, event_more_t *out);  // its map and minutes, when they're here
bool mapbox_has(const char *id);                            // is that map still on the card?
uint8_t *mapbox_png(const char *id, size_t *n);             // PSRAM, the caller's to free; NULL: none
const char *mapbox_demo(void);                              // remote: a made-up map in its place (the real one is fetched again). its id
#else
static inline void mapbox_init(void) {}
static inline void mapbox_tick(void) {}
static inline bool mapbox_on(void) { return false; }
static inline void mapbox_more(const now_event_t *e, event_more_t *out) { (void)e; (void)out; }
static inline const char *mapbox_demo(void) { return ""; }
static inline bool mapbox_has(const char *id) { (void)id; return false; }
static inline uint8_t *mapbox_png(const char *id, size_t *n) { (void)id; (void)n; return NULL; }
#endif
