// The weather and the speakers in a call Puffs started by itself, the Mac off (live_tools_logic.h). GPT's request comes
// in on the data channel; its own short task (PSRAM stack, only while there is something to do) asks Open-Meteo or the
// Music worker; the call's loop sends the results back (live.c run_solo).
#pragma once
#include <stdbool.h>
#include "sdkconfig.h"

#if CONFIG_PUFFS_LIVE_VOICE
void live_tools_begin(void);        // a call starts or ends: what an earlier one asked for is dropped
bool live_tools_ask(const char *name, const char *call_id, const char *args);   // the data channel's callback. false: not one of these
void live_tools_tick(void);         // the call's loop: starts the task when something waits
bool live_tools_refuse(const char *call_id);   // another function, the Mac lost: "the Mac isn't reachable", in words
// A lookup meant for the Mac, the Mac lost mid-call: words (your last) pick weather, music or draw, else a short "the
// Mac isn't reachable" (live_tools_logic.h). Answered as session.commentary.append
bool live_tools_delegate(const char *delegation_id, const char *words, bool draw);
// music by name asked by the Mac's GPT, in a call through the Mac (live.c, the Mac's 'L' "find"): answered to the Mac
void live_tools_find(const char *id, const char *room, const char *query);
bool live_tools_busy(void);         // asked for and not yet handed over
// the next result's event, yours to free (heap_caps_free); NULL: none ready. more: a function's output, so GPT is told
// to carry on after it (response.create); a lookup's commentary needs nothing more
char *live_tools_result(bool *more);
#endif
