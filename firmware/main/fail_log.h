// fail_log.h: a line in battery.log for something that went wrong, at most once in 10 minutes each (29 Dec: the harness
// reads them). Never words, names or titles in one. Pure, host-tested (tests/host/test_fail_lines.py).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#define FAIL_AGAIN_MS (10 * 60 * 1000)
#define FAIL_NEITHER_MS 2000
static inline bool fail_due(int64_t *next, int64_t now)   // next: the line's own, 0 at the start
{
    if (now < *next) return false;
    *next = now + FAIL_AGAIN_MS;
    return true;
}
typedef struct { int64_t since, next; } fail_neither_t;
static inline bool fail_looking(const fail_neither_t *f, int64_t now) { return f->since && now - f->since <= FAIL_NEITHER_MS + 100; }   // the tick mustn't pause yet
// Messages all the way up with neither the talking bar nor the microphone in sight, for more than 2 s. Each tick; true: say it
static inline bool fail_neither(fail_neither_t *f, bool up, bool bar, bool mic, int64_t now)
{
    if (!up || bar || mic) { f->since = 0; return false; }
    if (!f->since) f->since = now ? now : 1;
    return now - f->since > FAIL_NEITHER_MS && fail_due(&f->next, now);
}
