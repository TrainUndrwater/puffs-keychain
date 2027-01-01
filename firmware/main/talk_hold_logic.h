// A talk through a Wi-Fi drop: how long it is held, when it looks for a better access point and may move to one, and the
// voice kept meanwhile. Pure logic, host-tested (tests/host/test_talk_hold.py). talk_link.c and sync.c do the work.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---- the hold. Wi-Fi lost, or nothing in for CALL_RX_LOST_MS on a weak signal (wifi_roam_logic.h), ended the talk at once (31 Dec:
// carried away from one at -89 with one at -66 beside it). Now it waits for the sound to come back
#define HOLD_CARRIED_MS 10000    // carried, or moved in the last HOLD_MOVED_MS: another access point is likely near
#define HOLD_STILL_MS   6000
#define HOLD_MOVED_MS   5000
#define HOLD_BACK_MS    500      // sound this fresh: it's back (it comes about 48 times a second, in quiet too)
typedef enum { HOLD_NONE, HOLD_BEGAN, HOLD_ON, HOLD_BACK, HOLD_OVER } hold_ev_t;
typedef struct {
    int64_t since;               // when it began (on)
    int most;                    // how long it may last; never shortened while it does
    bool on, over;               // over: it ran out and nothing has come back since
} talk_hold_t;
// Several times a second while the talk is up. in_ms: since anything last came in; sound_ms: since OpenAI's sound or events did;
// moved: carried now or within HOLD_MOVED_MS. BEGAN, BACK and OVER come once each
hold_ev_t talk_hold_step(talk_hold_t *h, int64_t now, bool wifi, int rssi, int64_t in_ms, int64_t sound_ms, bool moved);

// ---- Wi-Fi is back and the talk's own link stays dead: one new link inside the same talk, while there is still time for it
#define RELINK_AFTER_MS  2000    // Wi-Fi has been there this long and still nothing comes: the old link won't wake up
#define RELINK_NEEDS_MS  3000    // about what a new one takes: with less of the hold left, none is begun (it is paid for)
typedef enum { RELINK_NO, RELINK_WAIT, RELINK_NOW } relink_t;   // WAIT: the link is known dead, Wi-Fi isn't good yet: the talk stays up
// used: this talk had its one. hold_ms: into the hold, -1: none. down: the link said it is gone. wifi_ms: since Wi-Fi was joined (or the
// hold began, if later) with nothing in, -1: no Wi-Fi
relink_t talk_relink(bool used, int64_t hold_ms, bool down, int64_t wifi_ms, int rssi);
// What the new session is told besides the talk so far (its event, as JSON): no second hello; said: your words nobody answered, or "";
// did: a tool was already asked for them (31 Dec: a timer set, its answer lost in the drop, would be set again). false: no room
#define RELINK_NOTE_MAX 768
bool talk_relink_note(char *out, size_t n, const char *said, bool did);

// Is what you say kept instead of sent? Without Wi-Fi, in a hold, and from TALK_QUIET_MS without sound on a weak signal (till the hold
// takes over, or not at all: then it's sent again)
#define TALK_WEAK_RSSI  (-75)
#define TALK_QUIET_MS   1000
bool talk_keep_voice(bool wifi, bool hold, int rssi, int64_t sound_ms);

// ---- looking and moving in a talk: one quick scan of the channel it is on, so the sound goes on meanwhile
#define TALK_LOOK_GAP_MS  5000   // carried, or no sound for TALK_QUIET_MS, or in a hold
#define TALK_LOOK_REST_MS 30000
// rssi: right now, not averaged. began: a hold began just now. last: the last look (0: none in this talk)
bool talk_look_due(int rssi, int64_t sound_ms, bool carried, bool hold, bool began, int64_t last, int64_t now);
// the channels to look on (bit c: channel c); 0: no look. cur: the one it is on; known: home's. Another channel cuts into the sound:
// only in a hold
uint16_t talk_look_chans(int cur, uint16_t known, bool hold);
// A better one was found at found_ms: move now, wait for a moment when nobody speaks, or let it go (the next look finds it again)
#define TALK_DYING_RSSI   (-82)  // or worse: at once, whoever speaks
#define TALK_MOVE_WAIT_MS 3000
typedef enum { TALK_MOVE_WAIT, TALK_MOVE_GO, TALK_MOVE_DROP } talk_move_t;
talk_move_t talk_move_when(int rssi, bool hold, bool speaking, int64_t found_ms, int64_t now);

// ---- the voice kept: packed 20 ms packets, oldest first. One task only
#define KEEP_BYTES   (32 * 1024)
#define KEEP_PACKETS 500         // 10 s
#define KEEP_PAUSE   10          // 200 ms of a pause is kept (as live_early): less to catch up with
typedef struct {
    uint8_t *buf;                // KEEP_BYTES; NULL: nothing is kept
    uint32_t r, n;               // bytes
    int packets, quiet;
    int kept, sent, lost;        // packets, in this talk
} talk_keep_t;
void talk_keep_put(talk_keep_t *k, const uint8_t *p, int len, bool voiced);   // full: the oldest goes
int talk_keep_get(talk_keep_t *k, uint8_t *p, int most);                      // its length, 0: none
// One packet of yours, every 20 ms: kept, or sent with what waits before it, in order and at twice the pace
typedef void (*talk_send_fn)(void *arg, const uint8_t *p, int len);
void talk_keep_pass(talk_keep_t *k, const uint8_t *p, int len, bool voiced, bool keep, uint8_t *tmp, int tmp_n, talk_send_fn send, void *arg);
