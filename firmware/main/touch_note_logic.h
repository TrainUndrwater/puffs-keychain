// touch_note_logic.h: what the glass says about a touch beyond where it is (29 Dec). The CST9217's report has a fifth byte per point the driver never reads (0 in every touch so far: Force
// alone still looks at it) and how many points it sees. And how the case moved meanwhile: a hand picking Puffs up. Kept per touch, one line for the longer ones that began on home. Pure
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define TN_BYTES      10      // the driver's one read: a point's 5 bytes, the count, 0xAB, 3 more
#define TN_LONG_MS    150     // shorter touches on home aren't logged
#define TN_LOOK_MS    500
#define TN_HOUR       20      // lines an hour at most ...
#define TN_HOUR_REST  12      // ... of which taps and drags: holds always find room
enum { TN_NONE, TN_TAP, TN_DRAG, TN_ALMOST, TN_HOLD, TN_EDGE, TN_CARRIED };   // what a touch on home became (ALMOST: held still, then not; EDGE, CARRIED: a hold refused)

typedef struct {
    bool down, made_up;       // made up: one of our own strokes, no finger
    uint8_t what;             // TN_NONE: not on home
    uint8_t points;
    int16_t mg0[3], mg;       // the case as it landed; the most away from that since, thousandths of g (-1: not looked at)
    int16_t x0, y0, off, off150, off300;   // px from where it began: now, by 150 and by 300 ms (-1: let go before)
    int64_t t0, up, woke;     // us: this touch, the last one's let-go, the last wake (0: none)
    int64_t since_up, since_woke;
    int64_t hour; uint8_t lines, rest;     // this hour's
} tn_t;

bool tn_report(const uint8_t *d, size_t n, uint8_t *size, uint8_t *points);   // false: no touch report
void tn_read(tn_t *t, bool down, int x, int y, uint8_t size, uint8_t points, bool made_up, int64_t now);
void tn_home(tn_t *t, int what);                   // only ever up: a hold stays one
void tn_moved(tn_t *t, const int16_t mg[3]);       // the motion sensor, while tn_look says so
bool tn_look(const tn_t *t, int64_t now);          // a finger on home, for as long as a hold takes to open
int tn_line(tn_t *t, int64_t now, char *out, size_t n);   // after the let-go was read: its line's length, 0: none
