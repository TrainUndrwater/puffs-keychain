// GPT calls while the Mac is off (21 Dec).
// Puffs keeps a copy of the Mac's OpenAI key and the call's settings (the
// "kit", from the Mac's GET /live/kit) and starts the call with OpenAI by itself when the Mac doesn't answer.
// The parts that need no hardware, tested on the Mac (tests/host/test_mac_off_calls.py).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include "live_logic.h"

// ---- the kit
#define KIT_V_MAX        32         // the Mac's version of it (16 hex now)
#define KIT_KEY_MAX      256
#define KIT_SESSION_MAX  8192       // the call's settings, JSON (about 3.4 KB on 21 Dec)
#define KIT_MOST_S       600        // ten minutes, as on the Mac, when it doesn't say
typedef enum { KIT_KEEP, KIT_STORE, KIT_ERASE } kit_act_t;
// What a GET /live/kit reply means. reached: an answer came at all; good: a 200's body had everything.
// 200 + good: keep this one. 204: ours is current. 410: the Mac has no key now, so ours goes too. Anything
// else (no answer, the Mac off, a bad body, 403, 500): ours stays, so calls still work with the Mac off
kit_act_t kit_reply(int status, bool reached, bool good);
// A 200's fields: a version, a key that fits in a header line, settings that are a JSON object
bool kit_fields_ok(const char *v, const char *key, const char *session);
int kit_most_ms(int most_seconds);   // the longest a call by itself may run, ms (60 s to an hour; 0 or less: ten minutes)

// ---- which way a call goes
#define LIVE_MAC_RETRY_BEFORE_MS 1200   // a connect that failed sooner than this is tried once more (within the same wait)
#define LIVE_MAC_WAIT_MS 3000       // with a kit: how long the Mac has to take the call before Puffs starts it itself
typedef enum { MAC_ANSWERED, MAC_UNREACHED } mac_reach_t;   // ANSWERED: its reply headers came, whatever the code
int live_mac_wait_ms(bool have_kit);                        // the Mac's connect + headers timeout
bool live_try_mac(bool mac_known_off, bool have_kit);       // false: go straight to OpenAI (the Mac is known to be off)
// Puffs' own way for every talk (a hidden setting, off until switched on): the same, the Mac on or not. Without a kit, or away, the Mac still
// takes it: a talk is never lost to the switch
bool live_own_way(bool own, bool have_kit, bool away);
// Its own start came to nothing before anything was paid for (no memory, the key refused): the Mac takes the talk after all, once. sent:
// the session was asked for and not plainly refused, so it may exist. ms: since the talk began, so that the Mac still has its time
#define LIVE_OWN_BACK_MS 6000
bool live_own_back(bool own, bool sent, bool stopping, bool mac_off, int ms);
bool live_refused(int status);                              // OpenAI made no session, and the Mac's own key may do better
// ...and what only the Mac's lookups were told: the day, the time and the town they live in (city "": not told). Its length, 0: no clock
#define LIVE_OWN_FACTS_MAX 200
size_t live_own_facts(char *out, size_t n, time_t now, const char *city);
void live_own_words(char *s);                               // the Mac isn't off then: the sentences that say so, put right in place
// After the Mac's try: start it with OpenAI? Only if the Mac never answered (an answer means it may have opened a
// paid session already), Puffs holds a kit, and it is at home (the kit is the home network's)
bool live_go_solo(mac_reach_t mac, bool have_kit, bool away);

// ---- OpenAI's door: the last connection's secrets, kept, so the next one skips the certificates (a new one: seconds of arithmetic
// in a talk's rush). Made in a quiet moment, and again before OpenAI's ticket for it runs out (18 h, 31 Dec)
#define LIVE_DOOR_S (12 * 3600)
#define LIVE_DOOR_RETRY_S 1800
bool live_door_due(bool have_kit, bool on, bool kept, int age_s, int tried_s);   // on: Wi-Fi is there. ages: seconds since, -1: never

// ---- a call by itself: when it ends. heard: the last words either way or Puffs' sound
#define LIVE_SOLO_QUIET_MS  60000    // a quiet minute, as the Mac's QUIET_SECONDS
#define LIVE_SOLO_OPEN_MS   15000    // OpenAI has this long to make the session
#define LIVE_SOLO_CLOSE_MS  15000    // after session.close, the wait for session.closed before the hang-up
live_end_t live_solo_check(int64_t now, int64_t began, int64_t heard, bool talking, int most_ms);

// ---- OpenAI's events on the "oai-events" data channel (the same names the Mac reads, companion/puffs_live.py)
typedef enum { EV_OTHER, EV_YOU, EV_PUFFS, EV_STARTED, EV_CLOSED, EV_ERROR, EV_DELEGATED } live_ev_t;   // DELEGATED: a lookup for the Mac
live_ev_t live_solo_event(const char *type);
// The session id OpenAI sent: letters, digits, _ and -, 1 to 200 of them (as puffs_live.py checks)
bool live_sid_ok(const char *sid);

// ---- the Mac lost mid-call (22 Dec: "Lost your Mac, so I ended the call" at -71 dBm). The sound
// goes straight to OpenAI, so the call goes on by itself: only if OpenAI's answer came (the session is there) and
// nothing else is ending it
bool live_carry_on(bool answered, bool stopping, bool down);

// ---- "the Mac is offline", debounced (owner: a "Mac not connected" notice while chatting). Only after 3 check-ins
// in a row and MAC_GONE_MS of them failing, and never during a call (it carries on by itself)
#define MAC_GONE_MS 15000
bool mac_gone(int failures, int64_t failing_ms, bool in_call);
