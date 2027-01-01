// The calendar card's map and drive time from Mapbox, asked for by Puffs itself (30 Dec): the parts
// that need no hardware (tests/host/test_maps.py). What is sent: an event's street and city, home's address, the two points. Never a
// title, a name, a note or an email. Never in a log: an address, a point, the token, a URL.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAPS_TOKEN_MAX  520
#define MAPS_HOME_MAX   161        // puffs_mapbox_kit.py HOME_MOST
#define MAPS_KIT_MAX    1100       // GET /map/kit, JSON: one NVS string
#define MAPS_URL_MAX    1400
#define MAPS_PIC        464        // the one picture, square: the full screen; the card's strip is its middle
#define MAPS_DAY_MOST   60         // requests a day, all of them
#define MAPS_DAY_EARLY  45         // ...and what nobody is looking at yet stops here: the rest is for a card on the glass
#define MAPS_DRIVE_S    (15 * 60)  // the drive again this often...
#define MAPS_DRIVE_FROM (2 * 3600) // ...in the time before the start
#define MAPS_TRIES      3          // an event's map, when nothing answers
#define MAPS_NAME_KM    100        // a place by its name: no further from home
#define MAPS_NEAR_KM    120        // an address without its city: only near home, never a guess
typedef struct { char token[MAPS_TOKEN_MAX], home[MAPS_HOME_MAX], v[33]; } maps_kit_t;
typedef struct { double lat, lon; bool ok; } maps_at_t;

bool maps_kit_read(maps_kit_t *k, const char *json);
typedef enum { MAPS_NONE, MAPS_STREET, MAPS_NAME } maps_ask_t;
maps_ask_t maps_ask(const char *ask);                            // an address with its number; a place's name; or nothing to ask (Zoom, Room 4, someone's house)
bool maps_has_city(const char *ask);
bool maps_url_find(char *out, size_t n, const char *ask, const maps_at_t *near, const char *token);
bool maps_find_read(const char *json, maps_at_t *at);            // only an address it is sure of
bool maps_find_fair(const char *json, maps_at_t *at);            // or one of medium confidence whose house number and street are the ones asked for: only near home
void maps_find_why(const char *json, char *out, size_t n);         // for the log, never where: "street, medium" (its kind, how sure), "nothing"
bool maps_url_name(char *out, size_t n, const char *ask, const maps_at_t *near, const char *token);   // by name, always near home
bool maps_name_same(const char *asked, const char *got);         // really that name: every word of it, and nothing new but "Center" and the like
bool maps_name_read(const char *json, const char *ask, const maps_at_t *home, maps_at_t *at);   // one such place near home; two of them: not sure, none
bool maps_place(const char *name, const char *addr, char *ask, size_t n);   // a place card's: its street, or its name and city. false: nothing to ask
bool maps_near(const maps_at_t *a, const maps_at_t *b, int km);
bool maps_url_map(char *out, size_t n, const maps_at_t *at, const char *token);
bool maps_url_drive(char *out, size_t n, const maps_at_t *from, const maps_at_t *to, int64_t arrive, const char *token);   // arrive 0: leaving now
int  maps_drive_read(const char *json);                          // minutes; 0: no way there, or not an answer
bool maps_drive_due(int64_t now, int64_t start, int64_t drove);  // drove: when it was last asked, 0 never
void maps_id(char out[12], int64_t start, const char *ask);      // "m" and ten hex digits: the picture's name on the card
// the pictures kept on the card, for the event and the places of the last talks: a fixed number, the oldest out
#define MAPS_KEEP       8
typedef struct { char id[12]; uint32_t age; } maps_kept_t;       // id "": free. age: a higher one is newer
int maps_kept_at(const maps_kept_t *k, const char *id);          // -1: not kept
int maps_kept_for(const maps_kept_t *k, const char *id, const char *stay);   // where to put it: its own place, a free one, the oldest's; never stay's
uint32_t maps_kept_age(const maps_kept_t *k);                    // the next one's
typedef struct { int32_t day, n; } maps_count_t;
bool maps_count(maps_count_t *c, int32_t day, int most);         // one more today? false: the limit
// What was found out today, by the map's id, so a restart asks for none of it again (31 Dec: 43 of the day's 60 were the same few things asked
// once more after each of 25 installs). Gone the next day. Never home, never a name or an address
#define MAPS_KNOWN      16
typedef struct { char id[12]; bool no; maps_at_t at; int64_t drove; int32_t drive; } maps_known_t;
typedef struct { uint32_t form; int32_t day; uint32_t next; maps_known_t k[MAPS_KNOWN]; } maps_today_t;
#define MAPS_TODAY_FORM 0x31444d31u
const maps_known_t *maps_known(const maps_today_t *t, int32_t day, const char *id);   // NULL: nothing yet today
void maps_know(maps_today_t *t, int32_t day, const maps_known_t *k);                  // the oldest gives way
typedef enum { MAPS_OK, MAPS_WAIT, MAPS_STOP } maps_say_t;       // MAPS_STOP: refused or its limit, no more today
maps_say_t maps_say(int status);
