// mailcal.h: Fastmail in a call while the Mac is off (mailcal_logic.h has the rules). The two sign-ins come from the Mac
// once, at home, over the sealed link (GET /mail/kit) and stay in flash. Everything big is in PSRAM and only there while
// something is asked.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "mycal_logic.h"
#include "notice_logic.h"
#include "sdkconfig.h"

#if CONFIG_PUFFS_LIVE_VOICE
void mailcal_init(void);
void mailcal_tick(void);                 // the main loop: flash is written only here; the hourly look at the Mac's kit
bool mailcal_ready(void);                // the sign-ins are here: a call by itself offers the tools
bool mailcal_look_again(void);           // "calagain": its calendars are looked for again in Fastmail, once Puffs is still. false: not now
void mailcal_call_begin(void);           // what the last call read, and its numbers, are forgotten
void mailcal_strangers(void);            // this call read the web: nothing is sent to anyone but the owner after that
bool mailcal_had_strangers(void);        // ...or a mail, an event, a note: words that aren't theirs
bool mailcal_read_private(void);         // this call read mail or the calendar: nothing from it becomes a camera note
// live_tools' task: one of mc_is_tool's, args as GPT sent them (NULL is fine). text: what GPT is told
void mailcal_do(const char *tool, const char *args, char *text, size_t n);
// mycal.c's task: the long events of the next days, places and notes as they came. -1: a calendar didn't answer, or a talk began
int mailcal_longs(int days, int64_t now, mcl_raw_t *raw, int most);
// ...and every event's days, two weeks back and two ahead. false: a calendar didn't answer, or a talk began: d is no use
bool mailcal_days(int64_t now, nt_days_t *d);
#endif
