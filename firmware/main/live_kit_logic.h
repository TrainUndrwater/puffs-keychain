// GPT calls while the Mac is off (owner, 21 Dec 6:59-7:00 PM: "this is just a personal device that never leaves
// home ... I'm not concerned about that"). Puffs keeps a copy of the Mac's OpenAI key and the call's settings (the
// "kit", from the Mac's GET /live/kit) and starts the call with OpenAI by itself when the Mac doesn't answer.
// The parts that need no hardware, tested on the Mac (tests/host/test_mac_off_calls.py).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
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
// After the Mac's try: start it with OpenAI? Only if the Mac never answered (an answer means it may have opened a
// paid session already), Puffs holds a kit, and it is at home (the kit is the home network's)
bool live_go_solo(mac_reach_t mac, bool have_kit, bool away);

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

// ---- the Mac lost mid-call (owner, 22 Dec 11:54 AM: "Lost your Mac, so I ended the call" at -71 dBm). The sound
// goes straight to OpenAI, so the call goes on by itself: only if OpenAI's answer came (the session is there) and
// nothing else is ending it
bool live_carry_on(bool answered, bool stopping, bool down);

// ---- "the Mac is offline", debounced (owner: a "Mac not connected" notice while chatting). Only after 3 check-ins
// in a row and MAC_GONE_MS of them failing, and never during a call (it carries on by itself)
#define MAC_GONE_MS 15000
bool mac_gone(int failures, int64_t failing_ms, bool in_call);
