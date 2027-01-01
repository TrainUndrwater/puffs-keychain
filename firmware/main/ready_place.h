// The place that is ready before anyone asks (ready_logic.h has the rules): looked up by Puffs itself while nothing goes on, or taken
// over from the Mac, with its map and the drive (mapbox.h). Kept on the memory card. Nothing of it runs in a talk but ready_tell.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "notice_logic.h"
#include "sdkconfig.h"
#if CONFIG_PUFFS_LIVE_VOICE
void ready_init(void);
void ready_tick(void);                                                   // the main loop
// live_tools' task, with the calendar's answer: the place for what is noticed in it, and its card waits for its name. how many letters
size_t ready_tell(const nt_days_t *d, int64_t now, char *out, size_t n);
#else
static inline void ready_init(void) {}
static inline void ready_tick(void) {}
#endif
