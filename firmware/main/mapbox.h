// mapbox.h: the map and the drive time on the calendar card, asked for from Mapbox by Puffs itself (maps_logic.h, 30 Dec).
// Made ahead for the one event Now shows, on a quiet Puffs, one connection at a time. A talk's place too (31 Dec), when its card came
// without the Mac's map: while that card is on the glass and the talk is over. The last MAPS_KEEP pictures lie on the card, the event's always among them.
// No token, no answer or its limit: the calendar card is words only, a place's too.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "event_logic.h"
#include "maps_logic.h"
#include "sdkconfig.h"

#if CONFIG_PUFFS_LIVE_VOICE
void mapbox_init(void);
void mapbox_tick(void);                                     // the main loop: the token's flash, and a look when one is due
bool mapbox_on(void);                                       // a look is on its way (mycal.c waits for it)
void mapbox_more(const now_event_t *e, event_more_t *out);  // its map (here, or on its way: mapbox_coming) and minutes
bool mapbox_coming(const char *id);                         // the event's: asked for, or about to be: its place on the card is kept
bool mapbox_place(const char *id, const char *ask);         // a place's card is on the glass (ask: maps_place; id: maps_id of 0 and it): is its map here? If not, it is wanted
void mapbox_talk_place(const char *json);                   // a talk Puffs runs itself shows this place's card: the drive from home too, asked for once, with its map
int  mapbox_drive(const char *id);                          // that card is on the glass: its drive in minutes. 0: may still come; -1: none will
int  mapbox_ahead(const char *id, const char *ask, int64_t at);   // the ready place's (ready_place.c): its map and the drive to be there at `at`, once, before any card. minutes; 0: not known
bool mapbox_has(const char *id);                            // is that map still on the card?
uint8_t *mapbox_png(const char *id, size_t *n);             // PSRAM, the caller's to free; NULL: none
const char *mapbox_demo(void);                              // remote: a made-up map, kept as the others are. its id
#else
static inline void mapbox_init(void) {}
static inline void mapbox_tick(void) {}
static inline bool mapbox_on(void) { return false; }
static inline void mapbox_more(const now_event_t *e, event_more_t *out) { (void)e; (void)out; }
static inline const char *mapbox_demo(void) { return ""; }
static inline bool mapbox_coming(const char *id) { (void)id; return false; }
static inline bool mapbox_place(const char *id, const char *ask) { (void)id; (void)ask; return false; }
static inline void mapbox_talk_place(const char *json) { (void)json; }
static inline int mapbox_drive(const char *id) { (void)id; return -1; }
static inline bool mapbox_has(const char *id) { (void)id; return false; }
static inline uint8_t *mapbox_png(const char *id, size_t *n) { (void)id; (void)n; return NULL; }
#endif
