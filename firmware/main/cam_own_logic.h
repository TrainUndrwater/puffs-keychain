#pragma once
// What the Cameras app shows and its mutes, kept on Puffs (31 Dec): the parts that need no hardware (tests/host/test_cam_own.py).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CO_CLOCK   1735689600LL     // 2025: a clock before this isn't set
#define CO_JUMP    120              // s: more than drift

// ---- mutes: each camera's, and the pause of all of them. Every change carries when it was made; the newest stands, on both sides
#define CO_PAUSE   "p"              // the pause's key; a camera's: "c" and ten hex digits of its Google id's SHA-1 (nest_id, puffs_cameras.cam_key)
#define CO_KEYS    9                // eight cameras (NEST_CAMS) and the pause
#define CO_FOREVER UINT32_MAX
typedef struct {
    char key[12];                   // "": a free place
    uint32_t until, at;             // epoch s; until 0: off. Made before the clock was set: Puffs' own uptime, moved once it is
    uint32_t up, after;             // made here since the start: when, by the uptime (0: not), and the change it took the place of
    bool told;                      // the Mac has it
} co_mute_t;
typedef struct { co_mute_t m[CO_KEYS]; int64_t base; bool dirty; } co_mutes_t;   // base: the clock less the uptime, 0 not set; dirty: to be saved
typedef struct { uint32_t magic, sum; struct { char key[12]; uint32_t until, at; } m[CO_KEYS]; } co_mutes_file_t;   // NVS
bool co_key_ok(const char *key);
// up: the uptime in s, from 1. Before anything else each time: the clock set or put right moves what was made here by the same amount
void co_clock(co_mutes_t *c, int64_t epoch, uint32_t up);
bool co_mute(co_mutes_t *c, const char *key, int minutes, uint32_t up);   // 0: off, -1: until it's taken off. false: no such key, no place
uint32_t co_left(const co_mutes_t *c, const char *key, uint32_t up);      // s, 0: not muted
bool co_quiet(const co_mutes_t *c, const char *key, uint32_t up);         // this camera or all of them
// What the Mac says it has: begin, one per entry, end. Nothing in it: nothing changes here
void co_heard_begin(co_mutes_t *c);
void co_heard(co_mutes_t *c, const char *key, double until, double at, uint32_t up);
bool co_to_tell(const co_mutes_t *c);                                     // the Mac doesn't have something (never before the clock is set)
int  co_say(const co_mutes_t *c, char *out, size_t n);                    // {"p":[until,at],...}; 0: no room
void co_mutes_pack(const co_mutes_t *c, co_mutes_file_t *f);
bool co_mutes_unpack(co_mutes_t *c, const void *p, size_t n, uint32_t up);   // under what was changed since the start

// ---- today's events, the newest first
#define CO_EV   8
#define CO_CAMS 4
#define CO_SETS 4
typedef enum { CO_OWN, CO_SEEN, CO_MAC } co_from_t;   // heard from Google here; an alert of the Mac's; a row of the Mac's own list
typedef struct { char id[24], where[32], line[128]; int64_t at; uint8_t pic, from; } co_ev_t;
typedef struct { char name[32], key[12]; } co_cam_t;
typedef struct {
    co_ev_t ev[CO_EV];
    co_cam_t cam[CO_CAMS];
    int64_t family_at;              // when family was said
    int32_t nev, ncam, family;
    uint8_t set[CO_SETS];           // the app's four switches, as the Mac last said
} co_list_t;
typedef struct { uint32_t magic, sum; co_list_t l; } co_list_file_t;      // the card
bool co_same_day(int64_t a, int64_t b);
bool co_put(co_list_t *l, const co_ev_t *e);          // false: nothing changed. An event of a new day takes the place of the days before
bool co_drop(co_list_t *l, const char *id);           // Puffs' own, taken back
void co_mac_begin(co_list_t *l);                      // the Mac's list comes whole: its rows from before go, Puffs' own stay
void co_merge(co_list_t *l, const co_list_t *kept);   // the card's, under what came since the start
void co_today(co_list_t *out, const co_list_t *l, int64_t now);
void co_list_pack(co_list_file_t *f, const co_list_t *l);
bool co_list_unpack(co_list_t *l, const void *p, size_t n);

// ---- the row's picture from the alert's still on the card, as the Mac makes it: px x px down to side x side, its corners the card's colour
void co_thumb(const uint16_t *still, int px, uint16_t *out, int side);
