// wifi_roam_logic.h: which access point Puffs joins and when it moves (24 Dec: in a far room, next to one
// access point, at -80 to -90 dBm on the far one). The plain fast scan took the first access point heard, scanning channels
// upward, and never moved. Pure logic, host-tested (tests/host/test_wifi_roam.py).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define ROAM_GOOD_RSSI    (-70)    // the last signal was this good: the fast path (its channel first) on the next join
#define ROAM_WEAK_RSSI    (-75)    // weaker than this...
#define ROAM_WEAK_MS      60000    // ...for this long, while idle: look for a better access point
#define ROAM_GAP_MS       600000   // at most one look every 10 minutes
#define ROAM_BETTER_DB    8        // move only to one this much stronger
#define ROAM_BOOT_MS      60000    // never in the first minute, nor before a new build is marked good
#define ROAM_FULL_FAILS   2        // the all-channel join failed this often in a row: today's plain join again

typedef enum { JOIN_PLAIN, JOIN_FAST_CHANNEL, JOIN_ALL_BY_SIGNAL } join_kind_t;

// How to join: by signal over every channel, unless the last good channel is known and was strong, or the
// all-channel join failed ROAM_FULL_FAILS times (then the plain join that worked until 24 Dec).
join_kind_t roam_join_kind(int last_rssi, int last_channel, int full_fails);

typedef struct {
    int64_t weak_since;   // 0: not weak
    int64_t last_look;    // 0: never
} roam_t;

// Called with the current signal every few seconds. True: start a scan now.
bool roam_should_look(roam_t *r, int rssi, int64_t now_ms, bool idle, bool settled);
// Weak long enough for a look, but held back because Puffs isn't idle or a new build isn't settled (26 Dec: a weak
// signal with no look said nothing in battery.log). True at most once per ROAM_GAP_MS (*last_note: 0 never): log why.
// Call after roam_should_look (it keeps r->weak_since).
bool roam_held_note(const roam_t *r, int rssi, int64_t now_ms, bool idle, bool settled, int64_t *last_note);

// Face uploads (27 Dec: a move happened mid-upload). A set of PUTs to /api/sprites counts as busy, from the first PUT
// until the commit, or until no PUT for ROAM_UPLOAD_QUIET_MS: no look, no move.
#define ROAM_UPLOAD_QUIET_MS  10000
#define ROAM_UPLOAD_WAIT_MS   4000   // the first PUT on a weak signal waits at most this long for its look (and move)
// puts_open: PUTs in progress; last_put_ms: the last one's start or end (0: none since the commit)
bool roam_upload_active(int puts_open, int64_t last_put_ms, int64_t now_ms);
// The first PUT of a set (no upload active yet), on a weak signal: one look first, whatever the 10-minute gap and the
// weak minute (idle: nothing else busy). True: start the look now (r->last_look is set).
bool roam_look_before_upload(roam_t *r, bool upload_active, int rssi, int64_t now_ms, bool idle, bool settled);

// The scan's answers (rssi per access point, same network): the index to move to, or -1 to stay.
int roam_pick(const int8_t *rssi, const bool *is_current, int n, int cur_rssi);

// "A", "B", ...: an access point's label in the log, by the order it was first seen (no addresses in logs)
char roam_label(const uint8_t bssid[6], uint8_t seen[][6], int *n_seen, int max);

// Roaming turns itself off (26 Dec): after a move, the connection lost and the joins after it (down to the plain one)
// failing for ROAM_GIVE_UP_MS with Wi-Fi on, roaming is off (the plain join, no moves) until the next install: NVS
// "roam_off" holds the first ROAM_OFF_ID bytes of the build's ELF sha256, and a new build doesn't match it.
#define ROAM_GIVE_UP_MS   600000
#define ROAM_OFF_ID       8

typedef struct {
    int32_t down_ms;   // Wi-Fi on but not joined, since the loss after a move
    bool armed;        // a move happened, and no join since has been a plain one that worked
} roam_guard_t;

void roam_guard_moved(roam_guard_t *g);               // a move to another access point starts
void roam_guard_up(roam_guard_t *g, bool moved_join); // joined; moved_join: to the access point the move chose
// every few seconds; true (once): turn roaming off now
bool roam_guard_tick(roam_guard_t *g, int dt_ms, bool wifi_on, bool connected);
// NVS "roam_off" (n bytes) against this build's ELF sha256: true while it's the build that turned roaming off
bool roam_off_this_build(const uint8_t *stored, int n, const uint8_t elf_sha[32]);

// Carried (27 Dec: docked in a far room at -78..-80 on AP A, carried near the other access point, a talk press
// at -82 took 4.2 s and was never heard). While motion_carried() (a steady walk, not a tap or a turn in the hand) and
// the signal is under ROAM_MOVING_RSSI: one look every ROAM_MOVING_GAP_MS, and one more ROAM_MOVING_GAP_MS after the
// walk stops. Never busy (a call, a recording, an upload, an install). Only carried + weak costs a scan (~1-2 s radio).
#define ROAM_MOVING_RSSI    (-67)
#define ROAM_MOVING_GAP_MS  30000
#define ROAM_AFTER_LATE_MS  300000   // busy when the after-walk look was due, and still 5 min later: let it go
typedef enum { LOOK_NONE, LOOK_MOVING, LOOK_AFTER_MOVING } roam_mv_kind_t;
typedef struct {
    int64_t last_look;    // the last moving look (0: never)
    int64_t after_done;   // the walk (its end time) whose after-look is done or dropped
} roam_mv_t;
// carried: motion_carried(); carry_end: its ended_ms (0: never carried). rssi: the averaged signal (roam_avg_t).
// True kinds set m->last_look = now. 28 Dec: after every stop the look always comes (put down next to the
// room's AP, joined to the far one at -64: no look, since -64 wasn't weak), unless the signal is better than
// ROAM_STILL_SKIP_RSSI; it waits only for after_busy (a call, a recording, a music search), up to ROAM_AFTER_LATE_MS.
#define ROAM_STILL_SKIP_RSSI  (-50)
roam_mv_kind_t roam_moving_look(roam_mv_t *m, bool carried, int64_t carry_end, int rssi, int64_t now_ms, bool idle,
                                bool after_busy);

// 28 Dec: one RSSI sample decided (a look "at -83 dBm" while the same scan heard the joined AP at -52). The weak
// gates use the average of the last ROAM_AVG_N readings. roam_avg_add(a, 0): not joined, forget them.
#define ROAM_AVG_N 3
typedef struct { int8_t s[ROAM_AVG_N]; uint8_t n, i; } roam_avg_t;
int roam_avg_add(roam_avg_t *a, int rssi);   // returns the average (0: none)
int roam_avg_get(const roam_avg_t *a);

// 28 Dec: a look was a full scan (~2.8 s). Now: the channels home's access points were last heard on (kept in RTC),
// active, ROAM_QUICK_DWELL_MS each (~150 ms for one channel); a full scan only when that hears no home AP.
#define ROAM_QUICK_DWELL_MS 120
// known: the channels kept; heard: home's channels in this scan (bit c: channel c); full: an every-channel scan
// (it replaces what was kept, so a channel the APs left is forgotten); a quick one only adds
uint16_t roam_chans_learn(uint16_t known, uint16_t heard, bool full);

// 28 Dec: a switch never on one scan (one look had the joined AP 26 dB off its neighbours). s1, s2: two consecutive
// quick scans by AP label index (0: not heard there); cur: the joined one's index; cur_avg: the averaged signal.
// The bar: the higher of cur_avg and the joined AP as heard in those scans. Moving (still false): the candidate
// ROAM_BETTER_DB over it in both scans (roam_pick2(s1, s1, ...): the first scan's value repeated, "worth a second
// scan?"). After a stop (still): the two scans averaged, ROAM_STILL_BETTER_DB is enough (Puffs is staying put).
// The index to move to, or -1.
#define ROAM_STILL_BETTER_DB 5
int roam_pick2(const int8_t *s1, const int8_t *s2, int n, int cur, int cur_avg, bool still);

// "wifi: look (KIND) at -N dBm (avg -M), MODE, S scans X ms, T ms, result: R"; returns the length written
int roam_look_text(char *out, int n, const char *kind, int rssi, int avg, const char *mode, int scans, int scan_ms,
                   int total_ms, const char *result);

// The look log's line (27 Dec): "wifi: look (KIND) at -N dBm, M ms, result: ..."
const char *roam_look_name(int kind);   // roam_mv_kind_t, or ROAM_LOOK_CALL / ROAM_LOOK_UNHEARD
#define ROAM_LOOK_CALL     10   // "before call"
#define ROAM_LOOK_UNHEARD  11   // "after 0-word call"

// A "none better" line at most this often (27 Dec: a look every 30 s while carried mustn't fill the log)
#define ROAM_NOTE_GAP_MS 120000
bool roam_note_due(int64_t *last_ms, int64_t now_ms);

// Access points heard (by label index, roam_label): their last signal, channel and when (0: never)
typedef struct { int8_t rssi; uint8_t ch; int64_t at; } roam_heard_t;
#define ROAM_HEARD_MS 60000   // heard this recently: still a choice
// the strongest one heard within ROAM_HEARD_MS, not cur, at least ROAM_BETTER_DB over cur_rssi: its index, else -1
int roam_heard_best(const roam_heard_t *h, int n, int cur, int cur_rssi, int64_t now_ms);
// the 2.4 GHz channels home's access points were heard on (bit c: channel c), for a look on those only
uint16_t roam_heard_channels(const roam_heard_t *h, int n);

// A talk press on a weak signal (ROAM_CALL_WEAK_RSSI): before the call opens, move to one ROAM_BETTER_DB better when
// that costs under ROAM_CALL_COST_MS: the last look's answers when it is under ROAM_CALL_FRESH_MS old, else a look
// on the known channels only (ROAM_CALL_LOOK_MS at most). Else the call opens as before.
#define ROAM_CALL_WEAK_RSSI (-72)
#define ROAM_CALL_FRESH_MS  20000
#define ROAM_CALL_LOOK_MS   400
#define ROAM_CALL_JOIN_MS   600    // a join to a known access point on its channel, typically
#define ROAM_CALL_COST_MS   1000
#define ROAM_CALL_WAIT_MS   4000   // after a switch, the most the call waits for Wi-Fi (the move or the way back)
typedef enum { CALL_GO, CALL_USE_LAST, CALL_LOOK_KNOWN } roam_call_plan_t;
roam_call_plan_t roam_call_plan(int rssi, int64_t now_ms, int64_t last_look, uint16_t channels);
bool roam_call_switch_ok(int look_ms, int channel);
typedef enum { CW_WAIT, CW_UP, CW_FAILED } roam_call_wait_t;
roam_call_wait_t roam_call_wait(int64_t waited_ms, bool connected);

// In a call (27 Dec: the call came up, the model heard 0 words, nothing came back and nothing was said). Never a look
// off-channel in a call (roam looks and the away network's home scan wait for it). The link watched every second:
// Wi-Fi lost, or nothing received for CALL_RX_LOST_MS on a weak signal: dropped. You spoke, quiet CALL_UNHEARD_MS
// after, none of it came back as words, on a weak signal: unheard. Either ends the call with its line on the bar.
#define CALL_RX_LOST_MS  3000
#define CALL_UNHEARD_MS  6000
typedef enum { LINK_OK, LINK_DROPPED, LINK_UNHEARD } call_link_t;
// rssi: now (0: unknown); rx_age_ms: since anything last came in (the Mac's beat, OpenAI's sound or events);
// talking: the call is up; utt, quiet_ms: your utterances so far and the quiet since the last; your_turns: heard as words
call_link_t roam_call_link(bool wifi_up, int rssi, int64_t rx_age_ms, bool talking, unsigned utt, int quiet_ms,
                           unsigned your_turns);
// After a call: you spoke, none of it came back as words, and the signal was weak at some point in it (min_rssi,
// 0 unknown): "Wi-Fi was too weak to hear you" and a look at once
bool roam_call_unheard(unsigned utt, unsigned your_turns, int min_rssi);

// Lost at home after being joined (27 Dec: after the call Puffs stopped reaching the Mac): when the last signal was
// weak (under ROAM_GOOD_RSSI), the next join is by signal over every channel, the strongest first, not the old
// access point's channel. Not when roaming is off or the all-channel join keeps failing (the plain join then).
bool roam_rejoin_by_signal(bool was_connected, int last_rssi, join_kind_t cur, bool roam_off, int full_fails);

// A look's hearing, for battery.log (27 Dec: router or antenna?): home's access points (label, channel, dBm) and the
// other networks' count and strongest (no names, no addresses). Returns the length written.
int roam_heard_line(char *out, int n, const char *labels, const uint8_t *ch, const int8_t *rssi, int k, int others,
                    int best_other);

// Joins (27 Dec review): the fast join after a nap targets the last strong access point itself (both home access
// points share a channel: the first heard on it could be the far one). By signal, a refusing one is passed over for
// the next strongest (the driver's failure_retry_cnt, ROAM_JOIN_RETRIES tries each) before a far one. The plain
// fallback (two failed all-channel joins) lasts until the next good join, not until a reboot.
#define ROAM_JOIN_RETRIES 2
bool roam_fast_targets(const uint8_t last_bssid[6]);   // a last strong access point is known
int roam_full_fails_after_join(void);                  // any good join: the strongest-first join again
