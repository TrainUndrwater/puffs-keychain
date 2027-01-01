// Camera alerts while the Mac is off (22 Dec). Puffs hears Google's events by
// itself on a subscription of its own, shows Google's words at once, takes one still from the camera's live view, and
// OpenAI says what happened, with the camera notes. With the Mac on, none of this runs.
// Google's sign-in comes from the Mac once (GET /camera/kit, sealed, at home) and is kept in NVS: it can open the
// cameras (the owner accepts that), it is never in a log line, and removing Puffs at myaccount.google.com/permissions
// ends it. A 410 from the Mac erases it.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "sdkconfig.h"

#if CONFIG_PUFFS_LIVE_VOICE
void nest_init(void);                    // boot: what NVS has
void nest_start(void);                   // its task
void nest_tick(void);                    // the main task: flash is written only here
bool nest_light(int64_t unheard_ms);     // main.c: the green dot by day may keep Wi-Fi on for this (nest_light_ok)
bool nest_hearing(void);                 // any task: Puffs hears Google itself now
void nest_make_room(void);               // a call is starting: a live view in progress gives its memory back first
#endif
