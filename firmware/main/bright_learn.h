// The slider's level, learned from the hand that moves it. No light sensor on the board: the time of day stands in for one.
// Every change by hand is kept at the moment it was made; at later wakes the level that belongs to that part of the day comes
// back by itself. No timer and no polling: worked out once, as the screen wakes, so nothing ever changes while someone looks.
// A change by hand always wins: it holds for an hour at least, and then until the day, as learned, moves on by itself.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// ---- the firmware's side (bright_learn.c), display lock held
void bright_learn_touch(int pct);                 // set by hand, the finger lifted
int  bright_learn_wake(int pct);                  // the screen comes on: the level for now (pct: as it is, nothing known better)
void bright_learn_rest(int pct, bool used);       // it goes to rest; used: someone touched it since it woke

// ---- the rules, no hardware in them
#define BL_STEP_MIN 10                            // when a change was made, to 10 minutes; not steps the level goes in
#define BL_N (1440 / BL_STEP_MIN)
#define BL_HOLD_SEC 3600                          // a change by hand holds this long whatever was learned
#define BL_MOVES 12                               // the learned day "moves on": this far from where it was at the change
#define BL_OLD_PCT 40                             // what was known keeps this share, so one odd evening isn't taken for a habit
#define BL_NEAR (180 / BL_STEP_MIN)               // ... less the longer ago in the day it was learned; none from 3 h on
#define BL_VER 1
typedef struct {
    uint8_t ver, held, level, ref, base;          // held: level is the hand's. ref: the learned level it replaced; base: under the newest point
    uint8_t gap;                                  // ... and how far back that came from (slots)
    uint8_t pad[2];
    int64_t since, last;                          // UTC s: when it was set, and up to when it has been learned
    uint8_t at[BL_N];                             // the day: the level from this moment on, 0: nothing known there
} bright_learn_t;

static inline bool bl_ok(const bright_learn_t *s)
{
    if (s->ver != BL_VER || s->level > 100 || s->ref > 100 || s->base > 100) return false;
    for (int i = 0; i < BL_N; i++) if (s->at[i] && (s->at[i] < 10 || s->at[i] > 100)) return false;
    return true;
}
static inline int bl_diff(int a, int b) { return a > b ? a - b : b - a; }
// what holds at slot: the newest point at or before it, round midnight too. gap: slots back to it. 0: nothing known at all
static inline int bl_prev(const bright_learn_t *s, int slot, int *gap)
{
    for (int g = 0; g < BL_N; g++) {
        const int v = s->at[(slot - g + BL_N) % BL_N];
        if (v) { *gap = g; return v; }
    }
    *gap = BL_N;
    return 0;
}
static inline int bl_near(const bright_learn_t *s, int slot, int *gap) { const int v = bl_prev(s, slot, gap); return *gap < BL_NEAR ? v : 0; }
static inline int bl_mix(int old, int v, int gap)
{
    if (!old || gap >= BL_NEAR || bl_diff(old, v) <= 2) return v;
    const int keep = BL_OLD_PCT * (BL_NEAR - gap) / BL_NEAR;
    return (old * keep + v * (100 - keep) + 50) / 100;
}
// slots gone by since last, at most a day
static inline int bl_passed(const bright_learn_t *s, int64_t now)
{
    const int64_t n = now / (BL_STEP_MIN * 60) - s->last / (BL_STEP_MIN * 60);
    return n < 0 ? 0 : n > BL_N - 1 ? BL_N - 1 : (int)n;
}
static inline bool bl_moves(const bright_learn_t *s, int slot) { return s->at[slot] && s->ref && bl_diff(s->at[slot], s->ref) >= BL_MOVES; }
// the hand's level was good up to now: what was known on the way comes nearer to it, and now is a point too
static inline bool bl_good(bright_learn_t *s, int64_t now, int slot, bool point)
{
    const int n = bl_passed(s, now);
    if (!s->held || !n) return false;
    if (now - s->since >= BL_HOLD_SEC) for (int k = 0; k < n; k++) if (bl_moves(s, (slot - k + BL_N) % BL_N)) return false;   // the day moved on under it: the next wake follows
    for (int k = n - 1; k > 0; k--) {
        uint8_t *a = &s->at[(slot - k + BL_N) % BL_N];
        if (*a) *a = bl_mix(*a, s->level, 0);
    }
    if (point) {
        // one change is one vote: a new point leans on what was known before it, not on the points it made itself
        const int64_t gap = s->gap + (now - s->since) / (BL_STEP_MIN * 60);
        s->at[slot] = s->at[slot] ? bl_mix(s->at[slot], s->level, 0) : bl_mix(s->base, s->level, gap > BL_N ? BL_N : (int)gap);
    }
    s->last = now;
    return true;
}
static inline void bl_touch(bright_learn_t *s, int64_t now, int min, int v)
{
    int slot = min / BL_STEP_MIN, gap;
    if (s->held && now >= s->since && now - s->since < 600 && bl_passed(s, now) < 2) {   // still looking for it: one change, not many
        slot = (slot - bl_passed(s, now) + BL_N) % BL_N;
        now = s->since;
    } else {
        bl_good(s, now, slot, false);
        s->base = bl_near(s, slot, &gap);
        s->gap = gap;
    }
    s->ref = s->base ? s->base : v;
    s->at[slot] = bl_mix(s->base, v, s->gap);
    s->ver = BL_VER;
    s->held = 1;
    s->level = v;
    s->since = s->last = now;
}
// at a wake: the level for now, 0: leave it as it is
static inline int bl_wake(bright_learn_t *s, int64_t now, int min)
{
    const int slot = min / BL_STEP_MIN;
    int gap;
    if (s->held) {
        if (now >= s->since && now - s->since < BL_HOLD_SEC) return 0;
        bool on = false;
        for (int k = bl_passed(s, now) - 1; k >= 0 && !on; k--) on = bl_moves(s, (slot - k + BL_N) % BL_N);
        if (!on) return 0;
        s->held = 0;
    }
    return bl_prev(s, slot, &gap);
}
