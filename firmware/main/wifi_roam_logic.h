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
// So weak that it hardly works (29 Dec: it stayed on one at -82 with another heard at -75):
#define ROAM_POOR_RSSI      (-80)
#define ROAM_POOR_GAP_MS    120000 // at most one routine look every 2 minutes there
#define ROAM_POOR_BETTER_DB 5      // still in both scans (roam_pick2)
#define ROAM_BOOT_MS      60000    // never in the first minute, nor before a new build is marked good
#define ROAM_FULL_FAILS   2        // the all-channel join failed this often in a row: today's plain join again

typedef enum { JOIN_PLAIN, JOIN_FAST_CHANNEL, JOIN_ALL_BY_SIGNAL, JOIN_BOOT_PICK } join_kind_t;   // BOOT_PICK: the boot scan chose it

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
// 29 Dec (the strongest one, and stay with it): carried, every reading stands alone (no average) and
// weak means a look at every 5 s tick, to whichever is 5 dB stronger in both scans
#define ROAM_MOVING_GAP_MS  4500
#define ROAM_AFTER_STOP_MS  5000
#define ROAM_MOVING_BETTER_DB 5
#define ROAM_MOVING_FULL_MS 60000   // home's channels heard nothing while carried: every channel at most this often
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
// Carried: against the signal right now. 29 Dec, a walk between two of them: four moves in 35 s. So for
// ROAM_LOCK_MS after a move (moved_at, 0: none) another has to be ROAM_LOCK_BETTER_DB better: it stays, unless it's really worse
#define ROAM_LOCK_MS        30000
#define ROAM_LOCK_BETTER_DB 12   // no lock at or under ROAM_POOR_RSSI: what was joined is dying
int roam_moving_bar(int64_t moved_at, int64_t now_ms);
int roam_pick_moving(const int8_t *s1, const int8_t *s2, int n, int cur, int live, int64_t moved_at, int64_t now_ms);
// No look and no move under a finger or while something slides (a join stopped the picture 484 ms); at ROAM_HOLD_WEAK_RSSI
// or worse that waits ROAM_HOLD_WEAK_MS at most. *since: when such a wait began (0: none)
#define ROAM_HOLD_WEAK_RSSI (-78)
#define ROAM_HOLD_WEAK_MS   15000
bool roam_hold(int64_t *since, bool in_hand, int rssi, int64_t now_ms);
bool roam_moving_full_ok(int64_t full_at, int64_t now_ms);   // full_at: the last look over every channel (0: never)
// how much stronger one had to be in those scans (for the log)
int roam_bar_db(const int8_t *s1, const int8_t *s2, int n, int cur, int cur_avg, bool still);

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

// The boot join (28 Dec: an install restarted Puffs downstairs and it fast-joined the upstairs AP it remembered).
// At each Wi-Fi start on home's network with its channels known (RTC): one quick scan of those channels first
// (ROAM_QUICK_DWELL_MS each), then a join straight to the strongest home AP heard (its BSSID and channel). The last
// AP is kept only when it may still be the right one (sticky: a deep-sleep wake or a Wi-Fi restart within
// ROAM_BOOT_STICKY_MS of last being joined; never after a cold boot or a software reset) and it is heard within
// ROAM_BOOT_KEEP_DB of the best. Never an AP more than ROAM_BOOT_KEEP_DB under the best heard. Nothing heard: the
// every-channel join by signal.
#define ROAM_BOOT_STICKY_MS  300000
#define ROAM_BOOT_KEEP_DB    3
// fast-last: the remembered AP kept; channel-scan: the strongest by the quick scan; full-scan: the strongest by the two
// full passes (ROAM_FULL_WEAK_RSSI); all-channel: the driver's every-channel join by signal (nothing heard / known)
typedef enum { BOOT_PATH_FAST_LAST, BOOT_PATH_CHANNEL_SCAN, BOOT_PATH_FULL_SCAN, BOOT_PATH_ALL_CHANNEL } roam_boot_path_t;
// first_start: the first Wi-Fi start since the chip reset; deep_wake: that reset was a deep-sleep wake; gap_ms: since
// Puffs was last joined at home (RTC time; <0 unknown)
bool roam_boot_sticky(bool first_start, bool deep_wake, int64_t gap_ms);
// rssi[i]: AP i as heard by the boot scan (0: not heard); last: the remembered AP's index (-1: not heard / none).
// The index to join, or -1 (nothing heard). *path: fast-last when the last one was kept, else channel-scan.
int roam_boot_pick(const int8_t *rssi, int n, int last, bool sticky, roam_boot_path_t *path);
const char *roam_boot_path_name(roam_boot_path_t p);
// "wifi: boot join 3901 ms from Wi-Fi start to IP (home, AP B -52 dBm, channel-scan; scan 140 ms heard A ch6 -71, B ch11 -52)"
// ap: the joined AP's label ('?' unknown), rssi its signal (0 unknown); path: a roam_boot_path_t, or -1 for an older
// join kind named by other (plain, away); labels/ch/heard: what the boot scan heard (k: 0, no scan ran; -1 scan heard
// nothing). Returns the length written.
int roam_boot_text(char *out, int n, int ms, const char *net, char ap, int rssi, int path, const char *other,
                   int scan_ms, const char *labels, const uint8_t *ch, const int8_t *heard, int k);

// 28 Dec: the quick looks scan only channels heard before, so an access point on another channel (or a missed beacon) was never
// heard. When the best home AP heard (or the joined one's averaged signal) is under ROAM_FULL_WEAK_RSSI: two full
// all-channel active passes, ROAM_FULL_DWELL_MS a channel (~1.6 s each), merged best-of-two; the two passes are the
// switch's usual two scans. At boot, after a stop, and while carried at most once every ROAM_FULL_MOVING_GAP_MS.
#define ROAM_FULL_WEAK_RSSI     (-68)
#define ROAM_FULL_DWELL_MS      120
#define ROAM_FULL_MOVING_GAP_MS 180000
#define ROAM_LOOK_BOOT          12
// s: the quick scan by label (0: not heard); cur_avg: the joined AP's averaged signal (0: none); kind: LOOK_MOVING,
// LOOK_AFTER_MOVING, ROAM_LOOK_BOOT (others: never); last_full_ms: the last full look (0: never)
bool roam_full_wanted(const int8_t *s, int n, int cur_avg, int kind, int64_t now_ms, int64_t last_full_ms);
void roam_merge_best(int8_t *out, const int8_t *a, const int8_t *b, int n);   // out[i]: the stronger heard (0: neither)

// AP letters that mean the same access point across restarts (28 Dec). One access point shows several addresses differing only in the
// last byte (per SSID / radio): grouped by the first 5 bytes under one letter, up to ROAM_AP_ADDRS last bytes counted.
// Kept in RTC (no-init, sealed) and NVS; never logged, only letters and counts.
#define ROAM_AP_MAX   6
#define ROAM_AP_ADDRS 4
#define ROAM_APS_MAGIC 0x41505331u
typedef struct {
    uint32_t magic;
    uint8_t n;
    uint8_t key[ROAM_AP_MAX][5];
    uint8_t tail[ROAM_AP_MAX][ROAM_AP_ADDRS];
    uint8_t ntail[ROAM_AP_MAX];
    uint32_t sum;
} roam_aps_t;
// the letter ('?' when full); *changed: 1 a new letter, 2 a new address under a known letter, 0 neither
char roam_ap_label(roam_aps_t *a, const uint8_t bssid[6], int *changed);
int roam_ap_find(const roam_aps_t *a, const uint8_t bssid[6]);   // its index, -1: not known (adds nothing)
void roam_aps_seal(roam_aps_t *a);
bool roam_aps_ok(const roam_aps_t *a);
// roam_heard_line with each letter's address count ("AP A (2 addr) ch6 -60 dBm" when more than one); addrs NULL: none
int roam_heard_line2(char *out, int n, const char *labels, const uint8_t *ch, const int8_t *rssi, const uint8_t *addrs,
                     int k, int others, int best_other);

// 28 Dec (boot-join-2): RTC_DATA_ATTR zero-initialised variables live in .rtc.bss, which IDF clears on every reset but
// a deep-sleep wake (cpu_start.c), so after an install (software reset) home's channels were 0, the boot scan was
// skipped and the driver's every-channel join ran ("all-channel", no heard list). Home's channels are kept in RTC
// no-init memory too, sealed; and with none known the boot goes straight to the full passes, never to no scan.
#define ROAM_CHANS_MAGIC 0x43484e31u
typedef struct { uint32_t magic; uint16_t chans; uint16_t pad; uint32_t sum; } roam_chans_keep_t;
void roam_chans_keep_seal(roam_chans_keep_t *k, uint16_t chans);
// the channels to use: the RTC ones when set, else the sealed no-init copy, else 0
uint16_t roam_chans_restore(uint16_t rtc_chans, const roam_chans_keep_t *k);
// the boot's first scan: 0 the quick one on chans, 1 the first full pass (no channels known)
int roam_boot_first_stage(uint16_t chans);
// The boot's next scan after a pass (iram-2, 28 Dec: two full passes took ~2.2 s each, 8.4 s to an address): after
// the quick one, a full pass when weak (ROAM_BOOT_FULL); after the full pass, a confirm scan of only the channels it
// heard home on (ROAM_BOOT_CONFIRM, ROAM_QUICK_DWELL_MS a channel, ~150 ms each), merged best-of-two with it; after
// that, or a full pass that heard nothing, the join (-1). *chans: the scan's channels (0: every channel), *dwell: ms.
#define ROAM_BOOT_QUICK   0
#define ROAM_BOOT_FULL    1
#define ROAM_BOOT_CONFIRM 2
int roam_boot_next(int stage, bool weak, uint16_t full_ch, uint16_t *chans, int *dwell);
// One boot pass, always logged: "wifi: boot scan quick 140 ms: heard AP A ch6 -70 dBm, AP B (2 addr) ch6 -78 dBm" or
// "wifi: boot scan full 1 1610 ms: heard none (err 0, 3 records total)". stage: 0 quick, 1 full, 2 confirm.
int roam_boot_pass_text(char *out, int n, int stage, int ms, const char *labels, const uint8_t *ch, const int8_t *rssi,
                        const uint8_t *addrs, int k, int err, int total);
