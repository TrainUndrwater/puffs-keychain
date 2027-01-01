// What's worth noticing in the calendar, worked out on Puffs itself (31 Dec):
// the last or first day of something, and two things at once. The rules are the Mac's (companion/puffs_notice.py,
// puffs_ahead.special), and only said when certain: a run is something on at least two weekdays in a row right before (or after);
// a day that couldn't be read, or an event whose days aren't known, says nothing. No hardware in here (tests/host/test_notice_puffs.py).
// Titles and towns are never logged.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NT_DAYS   14            // each side
#define NT_SPAN   (NT_DAYS + NT_DAYS + 2)     // the days read: 14 back, today, 15 ahead. A bit each
#define NT_RUN    2             // weekdays in a row, beside the day itself
#define NT_RUNS   200           // different titles in those days; more: nothing is said about first and last
#define NT_NEAR   16            // of today and tomorrow, in full
#define NT_FACTS  6
#define NT_WORDS_MAX 1200
#define NT_OLD_S  (6 * 3600)    // read again: a day that was added since
#define NT_HEAD   " Worth noticing (worked out from the calendar, certain; end your answer on it):"

typedef struct { uint32_t key, on; } nt_run_t;               // on: bit i: day (first + i)
typedef struct { int64_t start, end; uint32_t key; bool allday, seen; char title[64], area[48]; } nt_near_t;
typedef struct {
    int64_t at;                                              // when it was read (epoch s); 0: never
    int32_t today, runs_n, near_n;                           // today: a day number (nt_day)
    bool full;                                               // not everything fitted
    nt_run_t runs[NT_RUNS];
    nt_near_t near[NT_NEAR];
} nt_days_t;

int32_t nt_day(int64_t at);                                  // the local date as a day number
void nt_start(nt_days_t *d, int64_t now);
void nt_range(int64_t now, int64_t *from, int64_t *to);      // what to ask the calendar for (epoch s, local midnights)
void nt_add(nt_days_t *d, const char *title, const char *where, int64_t start, int64_t end, bool allday);
void nt_unsure(nt_days_t *d, const char *title);             // it repeats, on days that weren't told: never "last" or "first"
void nt_look(nt_days_t *d);                                 // a fresh reading: nt_add each of its events...
void nt_looked(nt_days_t *d, int64_t from, int64_t to);      // ...and what it no longer has between these is gone
void nt_area(char *out, size_t n, const char *where);        // "12 Elm Rd, Exampleton, XY 00000" -> "00000", else "": home\'s town is asked for then

typedef enum { NT_LAST, NT_FIRST, NT_LAST_OF, NT_FIRST_OF, NT_CLASH } nt_kind_t;
typedef struct { nt_kind_t kind; bool tomorrow; int a, b; uint32_t row; int n; } nt_fact_t;   // a, b: in near[]; row: the days in a row
int  nt_facts(const nt_days_t *d, int64_t now, nt_fact_t *f, int most);         // none unless it was read today
int  nt_words(const nt_days_t *d, int64_t now, char *out, size_t n);            // with NT_HEAD; "" when there is nothing. how many
// what kind of plan it is, by companion/plan_kinds.inc alone, as the Mac (puffs_plan.py). NEVER: nothing to go out after
typedef enum { NT_UNCLEAR, NT_KIDS, NT_COUPLE, NT_FRIENDS, NT_WORK, NT_NEVER } nt_plan_t;
nt_plan_t nt_plan(const char *title);
const char *nt_plan_who(nt_plan_t p);                        // the fixed words for OpenAI: all that is ever said of the plan; "": nothing
bool nt_plan_fits(const char *reason, nt_plan_t p);          // "kids menu": only with children along
// the one last or first day, today's before tomorrow's, worth going out after. false: none
typedef struct { int32_t day; char from[6], area[48]; nt_plan_t plan; bool tomorrow; uint32_t id; } nt_out_t;
bool nt_out(const nt_days_t *d, int64_t now, nt_out_t *o);
bool nt_due(const nt_days_t *d, int64_t now, bool changed);
