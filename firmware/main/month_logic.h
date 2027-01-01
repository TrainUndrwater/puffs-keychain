// One limit a month at OpenAI for Puffs and the Mac together (31 Dec). Two counts that never overlap: this one, what Puffs pays itself (its
// talks without the Mac, the part of one it carries on, its drawings, its place searches, its small asks: a camera's picture, the camera
// notes, music by name), and the Mac's (talks through it and all it asks).
// The Mac's rules (companion/puffs_live.py, puffs_bridge.py drawing_usd): $15 a month, $0.05 a minute, 15 s at least. Each side
// tells the other its whole sum for the month, never a piece to add, so one told twice or lost changes nothing: with every check-in
// "&p=202612.<ours>", and "oa": {month, mac, puffs} in the answer (puffs: ours as the Mac has it). No hardware in here (tests/host/test_month_count.py). Money in millionths of a dollar.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MO_CAP        15000000           // puffs_live.py DEFAULT_MONTHLY_USD
#define MO_START      12500              // START_SECONDS at USD_PER_SECOND: charged as the session is made
#define MO_DRAW       32300              // puffs_bridge.py DRAW_USD_STILL and _ANIMATED
#define MO_CHANGE     45000              // DRAW_USD_CHANGE: one whose count wasn't read
#define MO_CHANGE_OF(text, image, out) ((int)((text) * 5 + (image) * 8 + (out) * 30))   // EDIT_USD_*
#define MO_SEARCH     50000              // ready_logic.h RD_USD_MOST
#define MO_ASK        2500               // room for a small ask: no estimate below is over it
// A small ask's answer that came without its usage (cut off, timed out): as if this many tokens went in, and the most it may answer came
// out. The words are 4 bytes a token (as puffs_llm.py Stream guesses). NOT measured: the picture, and Sonos' tools with an answer of ours
#define MO_IN_PICTURE 1500
#define MO_IN_SONOS   15000              // its list of tools is 30 KB, and the second request carries the first's answer too
#define MO_WEB        10000              // a web search in a talk (puffs_live.py GPT_SEARCH_USD)
#define MO_IN_LOOK    6000               // a lookup in a talk whose answer doesn't say its usage: a guess, so that it isn't free
#define MO_OUT_LOOK   300
#define MO_CARRY_MS   60000              // after a carried talk: the Mac heard from by then was there all along, and counted it
#define MO_CLOCK      1735689600         // before this the clock isn't set
#define MO_TALK_FULL  "This month's live voice limit is used up."   // the Mac's own words
#define MO_DRAW_FULL  "This month's drawing limit is used up."

typedef struct { int32_t month, usd, loose; } mo_kept1_t;  // the file of the first day
typedef struct { uint32_t magic, sum; mo_kept1_t k; } mo_file1_t;
typedef struct {
    int32_t month, usd, loose;           // month: years * 12 + month. usd: ours. loose: spent before the clock was set
    int32_t mac;                         // the Mac's own sum this month, as last told
    int32_t base, joined;                // joined: since this start the Mac has said what it knows of ours; base: ours as the card had it till then
} mo_kept_t;
typedef struct { uint32_t magic, sum; mo_kept_t k; } mo_file_t;
typedef struct {
    mo_kept_t k;
    bool dirty, news;                    // not on the card yet; news: only the Mac's sum
    bool sure;                           // joined, and that is on the card: only then is ours said
    bool on, carry;                      // a talk of our own now; carry: the Mac made it, and was lost
    int64_t began;
    int checks;                          // the Mac's answered check-ins as it was lost
    bool wait;                           // a carried part, over: the Mac's or ours to count
    int64_t wait_at;
    int32_t wait_usd;
    int wait_checks;
} mo_t;

int32_t mo_month(int64_t now);                                  // 0: no clock
bool mo_ok(mo_t *t, int32_t month, int need);                   // room for this much more. No clock: yes
void mo_spend(mo_t *t, int32_t month, int usd);
void mo_begin(mo_t *t, int32_t month, int64_t ms);              // OpenAI made the session: its least is counted now
void mo_carry(mo_t *t, int32_t month, int64_t ms, int checks);  // the Mac lost: what it counted till here stays there
// An answer's cost from its own "usage" (reasoning is in its output tokens), at gpt-6-luna's prices (companion/puffs_llm.py PRICES). None
// of these asks has a web search, and Sonos' own tools have no price of their own. -1: no usage in it
int  mo_usage(const char *json, size_t n);
int  mo_ask_guess(int in, int out);                             // tokens
// An event of a talk Puffs runs itself, where OpenAI does the lookups (gpt-6.2-sol, puffs_live.py GPT_PRICES): what it says was spent.
// An answer that is over: its tokens. A web search that is over: MO_WEB. Anything else: 0. search: it was one
int  mo_talk_event(const char *json, size_t n, bool *search);
bool mo_talk_full(mo_t *t, int32_t month, int64_t ms);          // in a talk of our own: with its minutes till now the month is used up
void mo_end(mo_t *t, int32_t month, int64_t ms, int checks);    // twice, or with none begun: nothing
void mo_tick(mo_t *t, int32_t month, int64_t ms, int checks);
void mo_pack(mo_file_t *f, const mo_kept_t *k);
bool mo_unpack(mo_kept_t *k, const void *f, size_t n);          // either file, as a start finds it. false: torn, or not one
// What the check-in says of ours. "0.0": only that we count our own: with no clock, and till the Mac's answer was heard once since
// the start and the card has what came of it (said before, a power cut then would add what was spent since twice)
void mo_saved(mo_t *t, const mo_kept_t *k);                    // this is on the card (or there is none)
void mo_say(mo_t *t, int32_t month, char *out, size_t n);
// Its answer: ym 202612. Another month's is no use. The Mac's sum never goes down in a month. What the Mac knew of ours and the card had
// lost comes back once, under what was spent since. false: nothing taken
bool mo_heard(mo_t *t, int32_t month, int ym, int mac, int puffs);
