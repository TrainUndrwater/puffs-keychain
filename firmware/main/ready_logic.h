// One place looked up before anyone asks, for after a last or a first day (notice_logic.h nt_out), on Puffs itself. The Mac's rules
// (companion/puffs_ahead.py Ready): once per event, only with that day's hours confirmed, offered while it still makes sense. The Mac's
// own is taken over when it has one (GET /place/ready): never two searches while it is on. What OpenAI gets is made in rd_input alone:
// a town or ZIP code, "a family with children" or nothing of who comes (nt_plan_who), a small celebration, the day and the time. Nothing else: no title, name,
// street or home. No hardware in here (tests/host/test_ready_place.py). Never logged: the place, the town.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "notice_logic.h"

#define RD_TRIES     2                   // for an event
#define RD_DAY_MOST  2                   // searches a day, whatever happens (4 to 6 cents each, 31 Dec)
#define RD_AGAIN_S   (15 * 60)           // after one that failed, and between asks to the Mac
#define RD_MAC_GONE_S (10 * 60)          // not heard of for this long: the Mac is off, so Puffs looks itself
#define RD_STAY_MIN  90                  // open at least so long after the event ends
#define RD_LEFT_MIN  30                  // not offered in its last half hour
#define RD_USD_MOST  50000               // one whose answer never came: counted as this (4 to 6 cents each)
#define RD_TELL_MAX  900
#define RD_INPUT_MAX 360

typedef struct { char name[60], addr[90], hours[40], until[6], good[80], reason[2][80]; bool near; } rd_place_t;
typedef struct {
    uint32_t id;                         // its event (nt_out_t.id)
    int32_t day, tries, day_of, day_n;   // day: the event's. day_n searches on day_of
    int32_t month, month_usd;            // what they cost this month, in millionths
    char from[6];
    bool have, none, mac;                // none: looked, and nothing fitted. mac: the Mac found it
    int32_t drive;                       // minutes from home; 0: not known
    rd_place_t p;
} rd_kept_t;

typedef enum { RD_NOTHING, RD_ASK_MAC, RD_SEARCH } rd_act_t;
// what to do for this event now; a new event empties k (its day's count stays). mac: it answers; home: at home, where it hands things
// over; gone_s: since it last did. tried: the last try, either kind (epoch s)
rd_act_t rd_next(rd_kept_t *k, const nt_out_t *o, int64_t now, bool mac, bool home, int64_t gone_s, int64_t tried);
void rd_count(rd_kept_t *k, int64_t now);                                      // a search starts: counted before it is paid for

void rd_paid(rd_kept_t *k, int64_t now, int usd);                              // what a search cost, on this month
bool rd_forget(rd_kept_t *k, int64_t now);                                     // its day is over: the place goes, the day's count stays. true: it did, to be saved

bool rd_input(char *out, size_t n, const nt_out_t *o, const char *home_city, int64_t now);   // false: no town known, nothing is asked
char *rd_request(const char *model, const char *input, bool quick);            // the body; cJSON_free it
// OpenAI's answer. true: a place that fits. *usd: what it cost, in millionths
bool rd_read(const char *json, const nt_out_t *o, int64_t now, rd_place_t *p, int *usd);
bool rd_mac(const char *json, const nt_out_t *o, int64_t now, rd_kept_t *k);   // the Mac's: its own place for this very event, or "none". false: neither
bool rd_good(const rd_kept_t *k, const nt_out_t *o, int64_t now);              // still worth naming
size_t rd_tell(const rd_kept_t *k, bool tomorrow, char *out, size_t n);        // what goes with the calendar's answer
bool rd_card(const rd_kept_t *k, char *out, size_t n);                         // its card, with the drive
int64_t rd_at(const nt_out_t *o, int64_t now);                                 // when they'd get there (epoch s), for the drive
