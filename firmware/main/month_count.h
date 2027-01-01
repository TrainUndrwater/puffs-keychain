// The month's count (month_logic.h), kept on the card: puffs/month. Every call but month_init and month_tick is any task's, and
// touches no card and no flash.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "month_logic.h"
#include "sdkconfig.h"
#if CONFIG_PUFFS_LIVE_VOICE
void month_init(void);                   // at boot, the card there
void month_tick(void);                   // live_kit.c's own task, every 5 s: what changed goes to the card, never while a talk starts
bool month_ok(int need);                 // room for this much more this month
void month_spend(int usd);
// A small ask is over. sent: all of it went out. Refused (4xx, 5xx): nothing; a 200 without its usage, or no answer: the guess from in and out
void month_asked(bool sent, int status, const char *json, int n, int in, int out);
void month_talk_begin(void);             // a talk by itself: OpenAI made its session
void month_talk_event(const char *json, size_t n, bool *search);   // ...an event of it: what its lookups cost
bool month_talk_full(void);              // ...and the month is used up
void month_talk_carry(void);             // the Mac lost in one it made
void month_talk_end(void);
void month_say(char *out, size_t n);     // what a check-in says of ours (mac_status.c)
struct cJSON;
void month_heard(const struct cJSON *oa);   // the answer's "oa"; NULL: an older bridge
#else
static inline bool month_ok(int need) { (void)need; return true; }
static inline void month_spend(int usd) { (void)usd; }
static inline void month_asked(bool sent, int status, const char *json, int n, int in, int out) { (void)sent; (void)status; (void)json; (void)n; (void)in; (void)out; }
#endif
