// touch_sig_logic.h: the touch chip's own signal map (29 Dec: is there one that grows with pressure?). What may
// be sent to it and what its answers mean; how it's asked is in Hynitron's public driver (hyn_cst92xx.c). Host-tested
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define TSIG_INFO    28                  // bytes at 0xD1F4: lines, keys, size, check code, type, firmware
#define TSIG_MAX     640                 // crossings at most (a guard on what it says of itself)
#define TSIG_LINES   64
#define TSIG_MS      10000               // never longer in another mode
#define TSIG_LAND_MS 150                 // the landing doesn't count
enum { TSIG_R_INFO = 0xD1F4, TSIG_R_STATE = 0x0002, TSIG_R_MAP = 0x1000, TSIG_R_RX = 0x7000, TSIG_R_TX = 0x7200, TSIG_R_TOUCH = 0xD000 };
enum { TSIG_M_INFO = 0xD101, TSIG_M_NORMAL = 0xD109, TSIG_M_RAW = 0xD10A, TSIG_M_DIFF = 0xD10D, TSIG_M_HELLO = 0xD11E };
typedef struct { uint16_t tx, res_x, res_y, project, type; uint8_t rx, keys; uint32_t check, fw, sum; } tsig_info_t;
typedef struct { int total, peak, count, at; } tsig_mark_t;   // above the floor; the highest; how many over a quarter of it; which one
// The only bytes that ever go to the chip: a listed mode, "read done", or the address of a listed read. An address is a write
// too (0xD108 would start a firmware update), so nothing else gets out, whatever asks
bool tsig_may_send(const uint8_t *b, size_t n);
bool tsig_info(const uint8_t b[TSIG_INFO], tsig_info_t *i);    // false: not this chip, or lines that make no sense
int16_t tsig_val(const uint8_t *b, bool big);
bool tsig_big_first(const uint8_t *b, int n);                 // the order that gives the smaller numbers (no finger)
tsig_mark_t tsig_mark(const uint8_t *b, int n, bool big, int floor);
void tsig_centre(const uint8_t *b, int tx, int rx, bool big, int floor, float *x, float *y);   // of what's over the floor, px along each set of lines

// Force's Practice: a push, not a hold. The rule comes from 23 marked presses in Teach (29 Dec 6:34 PM: ten pushes marked with
// the lower button, ten holds, three clicks alone): within TR_WIN_MS the total climbs AND the finger's middle shifts, both a little.
// All ten pushes, no hold, no click. Where nobody clicked: 2:09 PM's four pushes and the roll pop, its eight others don't; 5:44 PM's
// one push of four (the others hardly climbed), no hold. The climb alone took a hold too, the shift alone a click and every finger that leaves. The case's own movement isn't used: a click moves it as well
#define TR_FROM_MS  300      // the landing is over
#define TR_MEAN_MS  40       // a stretch: the middle of this long; nothing fires before the first one is full
#define TR_WIN_MS   200
#define TR_CLIMB_MS 100      // the climb within this long
#define TR_CLIMB    80       // thousandths of the lowest stretch there (from 40 to 100 did as well)
#define TR_SHIFT    60       // tenths of a px (6 and 7 px did; holds shifted up to 5 without a climb, the pushes 7 at least)
// Those two are where it began: the Mac fits the same two numbers again as presses come in (companion/puffs_forcefit.py)
// now: a push made right as it lands, which has nothing left to climb: the first full stretches are this high already (0: not used).
// 29 Dec: at 0.3 s light landings were 1805 in the middle, 2596 at most, three marked pushes 2972 to 3205; five asked
// for in Teach come first. The climb after landing, and how long it goes on, tell nothing: both kinds level off alike
typedef struct { int climb, shift, now; } tr_rule_t;
#define TR_NOW_MS   300      // ... or gets there this soon after the first one: on home the chip's first map comes 0.26 to 0.49 s after the finger,
                             // and of four hard presses there none counted (30 Dec, 6:05 PM; it had to be before 360 ms). Later: a light hold creeps up
#define TR_STILL_MS 150      // ... and the finger moved less than this in the last moment
#ifndef TR_STILL_PX
#define TR_STILL_PX 5.0f
#endif
bool tr_rule_ok(tr_rule_t r);               // 5 to 20 %, 3 to 15 px, 1500 to 6000 or 0: nothing else is ever used
bool tr_rule_set(tr_rule_t r);              // false: out of range, and the one before stays
tr_rule_t tr_rule(void);
#define TR_FIRM     400      // nothing under this counts as a base: a finger that barely touched climbed by hundreds
#define TR_TAP_MS   300      // shorter, and still: a tap
#define TR_MOVE_PX  46       // moved this far while it landed: not a press (theirs shifted 13 px at most)
#define TR_SWIPE_PX 174      // three lines: a swipe (a roll: 118 px)
#define TR_KEEP     32
typedef struct {
    struct { int ms, total, mean; float x, y; } r[TR_KEEP];   // the last ones; the stretch that ends there (0: not full yet)
    int n, base;                            // base: the lowest stretch so far
    float x0, y0, bx, by, slide;            // where it landed; where it was as the first stretch was full; the most away from there, px
    int ms, climb, near, most, most_ms, fired_ms; // climb: thousandths; near, most: how close to a pop, thousandths (1000: it pops)
    float shift, top_shift;                 // tops: each by itself, over the whole press
    int top_climb, first, first_ms;         // first: how high the first full stretch was, and when
    bool moved, swiped, fired;
} tr_press_t;                               // all zero as a finger lands
bool tr_feed(tr_press_t *p, int ms, int total, float x, float y);   // each read: true as it fires, once a touch
// THE push, on home, in the Gallery and in Force's Practice: tr_feed's or this. Nothing opens by time any more (30 Dec), so a pop during any rest is wrong, however long. Also a push: the finger shifts as
// the rule says while the signal climbs by half the rule's, over a longer stretch. Both are measured from a moment ago, never from the
// landing: a slow creep adds up to nothing. Scored on 133 presses: 81 of 97 pushes at 0.60 s, pops on 2 of 36 that weren't (tr_feed
// alone: 57 and 0; the evening's looser one: 79 and 5)
#define PF_SLOW_MS   400     // the climb within this long
#define PF_CLIMB_SHARE 500   // thousandths of the rule's
bool tr_push(tr_press_t *p, int ms, int total, float x, float y);   // each read, in place of tr_feed
bool tr_quiet(const tr_press_t *p);         // it was a press, and nothing fired
bool tr_tap(const tr_press_t *p);

// Teach (30 Dec): 40 presses, each with its whole map, for what the total and the middle can't tell: a firm finger that only rests
// from a push made hard as it lands. No click and no pop: what was asked is what it was. Two halves alike, mixed, half of each kind
// in the middle, where home is pressed. The rule's number for a push on landing stays off till this is looked at
#define TM_ASKS    40
#define TM_HOLD_MS 1000      // a hold at least
#define TM_PUSH_MS 700       // a finger that rests and then pushes
#define TM_NOW_MS  350
#define TM_TAP_MS  600       // a tap at most
enum { TM_NONE, TM_PUSH, TM_FIRM, TM_NOW, TM_HOLD, TM_TAP, TM_SLIDE, TM_KINDS };   // light, then a push; firm, then a push; hard at once; firm and still; a firm tap; a firm slide
enum { TM_OK, TM_AGAIN };    // it was over too soon, went on too long, or slid: the same is asked again, in other words
typedef struct { uint8_t n, of; } tm_ask_t;                                // n of how many are done
typedef struct { int ms, top; bool swiped; } tm_press_t;                   // top: the highest total
void tm_new(tm_ask_t *a);
int tm_now(const tm_ask_t *a);                                             // TM_NONE: all done
void tm_place(const tm_ask_t *a, int *x, int *y);                          // where this one is asked for
int tm_judge(int asked, const tm_press_t *p);

// ---- a finger already resting on a screen, looked at for a push (press_force.h). It landed before the chip changed over: ms counts
// from then. Each read says whether to go on; everything but PF_ON is an end, and the chip goes back to normal at each
#define PF_FLOOR     25      // over this a crossing is a finger: with nobody there it went to 14 at most
#define PF_UNSEEN    3       // this many first maps without it: the chip took it for the empty glass
#define PF_MOVE_MS   100
#define PF_MOVE_PX   14      // moved this far within that, and its signal didn't grow by PF_MOVE_UP: as a drag moves. No pop while it does and
#define PF_MOVE_UP   30      // for PF_MOVE_MS after, but it's looked at on: a firm finger's push looks like that too, and ending there left the
                             // next pushes unseen, the finger still down (30 Dec 3:04 PM: four of five on home). Thousandths
#define PF_FAR_PX    60      // this far from where it was first seen: a drag, and the glass goes back to it
#define PF_MOST_MS   8000    // never longer, from the landing: a finger may rest for seconds, and then push
enum { PF_ON, PF_PUSHED, PF_LIFTED, PF_MOVED, PF_LATE, PF_UNSEEN_END, PF_BROKEN };
typedef struct { tr_press_t p; int reads, up, slid; float x0, y0; } pf_t;      // all zero at first
int pf_feed(pf_t *f, int ms, const tsig_mark_t *k, float x, float y);

// ---- is the finger the glass speaks of still there? The driver reads only when the chip calls, and says "down" till it's told otherwise:
// a finger that leaves while the chip is away or being reset is never told of. 30 Dec 3:05 PM: down for 13 minutes, home took no
// touch and the screen stayed on. So the chip itself is asked: after every such stay, and when a finger hasn't moved a px for a while
#define TG_STILL_MS 700
#define TG_NONE_MS  200      // nothing at all from it for this long: nobody is there (after a reset it finds a finger within 90)
#define TG_UP_MS    30       // it says "none" for this long
enum { TG_UNKNOWN = -1, TG_UP, TG_FINGER };
typedef struct { int x, y; bool down, doubt, gone; int64_t still, since, up; } tg_t;   // all zero at first; us
int tsig_touch(const uint8_t b[10]);                                       // what the chip's own report says
bool tg_down(tg_t *g, int64_t now, bool away, bool down, int x, int y, int (*ask)(void));   // each read of the glass: whether a finger is there. away: the chip is in another mode
