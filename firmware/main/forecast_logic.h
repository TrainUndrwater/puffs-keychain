// The forecast fetched by Puffs itself, with the Mac off (owner, 22 Dec 8:54 AM). Open-Meteo, as on the Mac
// (companion/puffs_forecast.py): free, no key; it gets a rough location (two decimals) and nothing about who asks.
// The parts that need no hardware, compiled and tested on the Mac (tests/host/test_solo_tools.py), which also checks
// that this file and puffs_forecast.build() make the same card from the same answer.
//
// Read in place, never through cJSON: in a call malloc() keeps small blocks in internal RAM (live.c SMALL_IN_CALL),
// and a forecast is hundreds of them.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#define WX_KEEP_MS   (10 * 60 * 1000)   // the same place asked again: the same answer
#define WX_BODY_MAX  (32 * 1024)        // more than a forecast (~2 KB) or five towns (~6 KB)

typedef struct {
    char city[48], tz[48];
    double lat, lon;
    bool ok;
} wx_place_t;

// ---- home, from the Mac's kit (live_kit.c), kept as one line: "47.61|-122.33|Area/City|Town"
bool wx_place_set(wx_place_t *p, const char *city, double lat, double lon, const char *tz);
bool wx_place_line(char *out, size_t n, const wx_place_t *p);
bool wx_place_read(wx_place_t *p, const char *line);

// ---- the addresses
int wx_url(char *out, size_t n, const wx_place_t *p);                 // its length, or -1
int wx_town_url(char *out, size_t n, const char *town);
void wx_town_split(const char *said, char *town, size_t tn, char *region, size_t rn);   // "Paris, Texas"
// The town in a geocoding answer whose state or country is region ("": the first). false: none
bool wx_town_pick(const char *json, const char *region, wx_place_t *out);

// ---- the answer: the chat's weather card (JSON) and the words for GPT. false: not a forecast
bool wx_build(const char *json, const char *city, char *card, size_t cn, char *words, size_t wn);

// ---- Now's weather line (29 Dec): what's coming, not what the window shows. at: Puffs' own local time, "2026-12-29T14:05"
// (the answer may be up to WX_NOW_MAX_MS old). false: nothing to say
#define WX_NOW_FRESH_MS (30 * 60 * 1000)        // Now asks again only when it's older
#define WX_NOW_MAX_MS   (3 * 60 * 60 * 1000)    // no newer answer: the line goes
typedef struct { char kind[16], title[40], sub[40]; int code, is_day; char mid[40]; } wx_now_t;   // code, is_day: the sky right now (-1: not said); mid: the day's high and low (""
    // not known), today's, or tomorrow's under a title about tomorrow; sub never says that low again
bool wx_now(const char *json, const char *at, wx_now_t *out);
