// Long events read by Puffs itself from Fastmail (30 Dec): the parts
// that need no hardware (tests/host/test_mycal.py). The rules: longer than an hour, never all-day, not over, today or tomorrow; the place and the notes as plain words, links
// and join blocks out. Nothing here is ever logged or goes to a model.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "now_logic.h"

#define MCL_LONGER_S   3600
#define MCL_MOST       8           // as many as Now keeps (now.h NOW_EVENTS)
#define MCL_NOTES      240
#define MCL_EVERY_S    (20 * 60)
#define MCL_RETRY_S    (5 * 60)
typedef struct {   // one as it came: its place and notes still raw, their lines kept
    int64_t start, end;
    char title[96], where[300], notes[2400];
} mcl_raw_t;
typedef struct {   // ...and as Puffs keeps it
    int64_t start, end;
    char title[64], place[64], street[64], notes[256];
    char ask[212];                 // for the map: "street, city, state zip, country" as it stands there (31 Dec: without its state Mapbox wasn't sure), or the name with its city; empty: no map, never a guess
} mcl_event_t;

bool mcl_wanted(int64_t start, int64_t end, bool allday, const char *title, int64_t from, int64_t to, int64_t now);
// into a list by start, the same event of a second calendar once (the one with a place stays). n: how many there are now
int  mcl_keep(mcl_raw_t *list, int n, int most, const mcl_raw_t *one);
void mcl_plain(char *out, size_t n, const char *s);                       // only letters the fonts have, single spaces
void mcl_notes(char *out, size_t n, char *raw);                           // raw is used up
bool mcl_where(const char *raw, char *place, size_t pn, char *street, size_t sn, char *city, size_t cn);   // true: could be on a map
void mcl_event(mcl_event_t *out, mcl_raw_t *raw, const char *home_city);
// read now? at: when it last went well, tried: when last asked (epoch s; 0 never); day: another day than it was read on
bool mcl_due(int64_t now, int64_t at, int64_t tried, bool day);
