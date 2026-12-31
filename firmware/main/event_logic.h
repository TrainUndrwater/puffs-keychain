// The calendar card in Messages (30 Dec): the parts that need no screen (tests/host/test_event_card.py).
// A tap on Now's calendar cell (now.c) makes its JSON from the event and what the calendar says of it (mycal.c: place, street, notes;
// mapbox.c: a map's id, the minutes from home), with the words for this moment; place_card.c draws it:
//   {"event":1,"when":"Tomorrow, 1:30 to 4:30 PM","title":"...","where":"...","street":"...","chips":["22 min drive","Leave by 1:08"],
//    "notes":"...","map":"p0123456789","addr":"..."}
// What there is nothing for isn't in it. None of these words is ever logged.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "now_logic.h"
#include "place_logic.h"

#define EVENT_NOTES_MAX 256
#define EVENT_JSON_MAX  1400
#define EVENT_C_WHEN    0xC23127
#define EVENT_C_CHIP    0xECEDF1
typedef struct {   // what a long event has besides its title and times
    char title[64], place[64], street[64], notes[EVENT_NOTES_MAX], map[PLACE_ID_MAX + 1], addr[PLACE_ADDR_MAX];
    int drive_min;
} event_more_t;
typedef struct { char when[48], title[64], place[64], street[64], notes[EVENT_NOTES_MAX], map[PLACE_ID_MAX + 1], addr[PLACE_ADDR_MAX], chips[2][32]; int nchips; } event_card_t;

void event_when(int64_t start, int64_t end, int64_t now, char *out, size_t n);   // "Today, 11:30 AM to 1 PM"; "Now, ends 4:30 PM"
int event_chips(int64_t start, int64_t end, int64_t now, int drive_min, char out[2][32]);   // the drive, then when to leave or what's left
bool event_card_json(char *out, size_t n, const now_event_t *e, const event_more_t *m, int64_t now, bool map);   // map: it can be had now
bool event_is_json(const char *json);
bool event_parse(const char *json, event_card_t *c);
