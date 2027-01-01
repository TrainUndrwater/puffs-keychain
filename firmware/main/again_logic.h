// A request to the Mac lost in a Wi-Fi drop: may it be sent once more? And an alert marked done or cleared, kept till the Mac has it.
// Pure logic, host-tested (tests/host/test_again.py). again.c waits and logs; watch.c and music.c, which send them, ask it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define AGAIN_MS 5000        // Wi-Fi back later than this after the failure: not sent again

// NO: never, or on no list. UNSENT: only when it never left Puffs (twice would do it twice). SAFE: twice is as once
typedef enum { AGAIN_NO, AGAIN_UNSENT, AGAIN_SAFE } again_t;
again_t again_kind(bool post, const char *path, const char **name);   // name: for the log, no rooms and no ids
// left: it was on its way. status: 0 when no answer began. lost: Wi-Fi was lost, or changed its access point, meanwhile
bool again_may(again_t k, bool left, int status, bool lost);

// ---- "done" and "no" for an alert: a lost one brought the alert back with the next list. Under one lock, or one task
#define MARKS         16
#define MARK_SOON_MS  2000
#define MARK_RETRY_MS 30000
#define MARK_REFUSED  5      // answered, but not with a yes, this often: given up (the alert comes back)
#define MARK_KEEP_MS  (24 * 3600 * 1000LL)   // ...and never heard by the Mac for a day: too
typedef struct { char id[24], a[8]; int64_t since, at; int tries, refused; } mark_t;
typedef struct { mark_t m[MARKS]; } marks_t;
bool mark_is(const char *a);                                                       // one of the two
void marks_add(marks_t *q, const char *id, const char *a, int64_t now);            // full: the oldest goes
const mark_t *marks_due(const marks_t *q, int64_t now);                            // the next to send, NULL: none
typedef enum { MARK_KEPT, MARK_HAS_IT, MARK_GIVEN_UP } mark_end_t;
mark_end_t marks_answer(marks_t *q, const char *id, int status, int64_t now);
bool marks_has(const marks_t *q, const char *id);                                  // not shown again meanwhile
