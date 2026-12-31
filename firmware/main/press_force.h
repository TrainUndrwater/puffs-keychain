// press_force.h: THE push, for anything a finger can rest on (docs/PUSH.md). All of it is here: when a
// finger counts as resting, the look at the chip's signal (touch_sig.c), the giving way as hard as it presses, the buzz, the
// pop's spring, the going back. A screen only says what it is (press_kind_t). LVGL's task, display lock held.
//
// A push answers at once, also after seconds of rest. One that just stays is nothing, ever (30 Dec). Only with "Push to
// switch" off in Settings a plain hold answers instead.
#pragma once
#include <stdbool.h>
#include "gesture_physics.h"
#include "lvgl.h"
enum { PRESS_PUSH = 1, PRESS_HOLD, PRESS_OFF };
#define PRESS_MOST      0.88f    // how small a thing gets under a firm finger: a face, a whole picture (a light one: 0.98)
#define PRESS_MOST_TILE 0.82f    // ... a small one: as easy to see
#define PRESS_EASE_MS   350      // the way in, for a screen's own log: frames after this are of a finger that rests
typedef struct {
    bool (*then)(lv_obj_t *o, int how);          // popped (PRESS_PUSH or PRESS_HOLD), never on a tap or a scroll: open what's ready. true: it did, and goes on from the size it has; false: nothing opened, it eases back
    float most;                                  // PRESS_MOST or PRESS_MOST_TILE
    void (*give)(lv_obj_t *o, float size);       // draw it this large (1: as it was). NULL: nothing moves
    void (*ready)(lv_obj_t *o, bool on);         // true: a finger rests on it: make what the giving and the pop need, move nothing; false: it's over, whichever way. May be NULL
    const char *(*no)(void);                     // why a push would open nothing now, NULL: it may. May be NULL
    void (*refused)(lv_obj_t *o, int why, const char *no);   // it won't be looked at: why (hp_why_t: near the edge, carried), or no()'s words. May be NULL
} press_kind_t;                                  // static const, one a kind of thing

// Once, as the thing is made. A tap or a scroll goes on as if this weren't there. By the pop the finger counts as gone: the thing hears
// PRESS_LOST (LVGL's own once more as it lifts), and no tap
void press_force_arm(lv_obj_t *o, const press_kind_t *k);
void press_force_disarm(lv_obj_t *o);            // a push there means nothing for now: no pop either
// A screen whose own code follows the finger (home): as it lands; and when it moved, let go or the screen closed
void press_force_touch(lv_obj_t *o, const press_kind_t *k, lv_indev_t *in);
void press_force_left(void);
// What popped goes on to where it opens, from `from` to `to`; or back again, no further than it was
void press_force_spring(void *obj, gp_apply_cb apply, gp_done_cb done, float from, float to);
void press_force_back(void *obj, gp_apply_cb apply, gp_done_cb done, float from, float to);
// Force's Practice, which has the chip to itself (tsig_try): each tick, the same buzzes, and the size of what it shows. press: how many
// landed; pops: how many were pushes; signal: the chip's; ms: since it landed, -1 no finger
float press_force_practice(unsigned press, unsigned pops, int signal, int near, int ms, int rests, int dt_ms);

void press_force_was(const char *what);          // for the record, up to 2.5 s later: "slip": opened, and left at once
void press_force_act(bool firm);                 // a test's: the next press that rests is light, then pops by itself; firm: it presses hard for a while first
bool press_force_on(void);                       // Settings > Display > "Push to switch"
void press_force_set(bool on);
