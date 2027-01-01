// The weather and the speakers in a call Puffs started by itself, the Mac off (live_tools_logic.h). GPT's request comes
// in on the data channel; its own short task (PSRAM stack, only while there is something to do) asks Open-Meteo or the
// Music worker; the call's loop sends the results back (live.c run_solo).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "forecast_logic.h"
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
// Now's forecast (29 Dec): kept apart from the calls' own. ask: as Now opens; fetched only when the kept one is over
// WX_NOW_FRESH_MS old, never on a timer or in a talk. now/card: from the kept one, up to WX_NOW_MAX_MS old; false: none
#define LT_CARD_MAX 640
void lt_forecast_ask(void);
bool lt_forecast_now(wx_now_t *out);
void lt_forecast_card_sync(void);
bool lt_forecast_card(char *out, size_t n);
// left: the rooms the Mac left out to ask about first ("Den|Loft"), or NULL
void live_tools_find(const char *id, const char *room, const char *query, const char *left, bool take);   // take: even off a TV that is on
void live_tools_include(const char *id, bool yes, bool own, const char *said);   // the answer to that question ('L' "include"), answered to the Mac too. own: the Mac found it in their words; else said: those
void live_tools_first(const char *id, const char *action, const char *room);   // the room music starts in first, asked through the Mac ('L' "first"): set here, answered to the Mac
void live_tools_remind(const char *id, const char *action, const char *when, const char *what);   // a reminder or timer asked for through the Mac ('L' "remind"): kept here, answered to the Mac
void live_tools_go_on(const char *id);   // "play" with no music named, heard by the Mac's GPT ('L' "go_on"): music_ask_go_on, answered to the Mac ("none": neither)
bool live_tools_busy(void);         // asked for and not yet handed over
// the next result's event, yours to free (heap_caps_free); NULL: none ready. more: a function's output, so GPT is told
// to carry on after it (response.create); a lookup's commentary needs nothing more
char *live_tools_result(bool *more);
#else
#define LT_CARD_MAX 640
static inline void lt_forecast_ask(void) {}
static inline void lt_forecast_card_sync(void) {}
static inline bool lt_forecast_now(wx_now_t *out) { (void)out; return false; }
static inline bool lt_forecast_card(char *out, size_t n) { (void)out; (void)n; return false; }
#endif
