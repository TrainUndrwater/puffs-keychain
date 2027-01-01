// mycal.h: today's and tomorrow's long events, read by Puffs itself from Fastmail (mycal_logic.h has the rules). One source for Now's
// event row and the calendar card. What was read last stays through a failure and a restart (on the card). Titles, places and notes
// are never logged.
#pragma once
#include <stdbool.h>
#include <string.h>
#include "event_logic.h"
#include "notice_logic.h"
#include "sdkconfig.h"

#if CONFIG_PUFFS_LIVE_VOICE
void mycal_init(void);
void mycal_tick(void);                                            // the main loop: starts a look when one is due and nothing goes on
int  mycal_long(now_event_t *ev, int most);                       // the ones that aren't over, by start. how many
bool mycal_more(const now_event_t *e, event_more_t *out);         // the place and notes of one of them
bool mycal_ask(const now_event_t *e, char *out, size_t n);        // what its map is asked with (mycal_logic.h); false: nothing
bool mycal_on(void);                                              // a look is on its way
bool mycal_days(nt_days_t *d);                                    // two weeks each way, for a last or a first day (notice_logic.h); false: not read yet
#else
static inline void mycal_init(void) {}
static inline void mycal_tick(void) {}
static inline bool mycal_on(void) { return false; }
static inline int mycal_long(now_event_t *ev, int most) { (void)ev; (void)most; return 0; }
static inline bool mycal_more(const now_event_t *e, event_more_t *out) { (void)e; memset(out, 0, sizeof(*out)); return false; }
#endif
