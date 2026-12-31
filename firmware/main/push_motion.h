// push_motion.h: how a push moves what it's on, the same on home, in the Gallery, on the speaker tiles and in Practice. The thing follows
// the finger: a light touch presses it in a little, a firm one far, and there it pops and springs on (30 Dec). No waiting: from the chip's
// first map on. A light finger that then pushes is shown how close that is. Pure.
#pragma once
#include <stdbool.h>
#define PM_LIGHT     1500        // the chip's signal of a finger that only rests (30 Dec: 1350 to 1700)
#define PM_FIRM      2400        // ... of a firm one, where the rule names none
#define PM_REST      167         // of 1000: a light finger's share, so that it's seen that it's there (a face: 2 %)
#define PM_NEAR_FROM 500         // of 1000: a finger that only rests comes this close to a push
#define PM_JITTER    25          // of 1000: smaller changes move nothing
#define PM_IN_S      0.16f       // follows: a spring without a bounce (gesture_physics.h)
#define PM_IN_D      1.0f
#define PM_BACK_S    0.24f       // let go, or it drags: back
#define PM_BACK_D    0.80f
#define PM_POP_S     0.26f       // the pop: from 1 (pressed) to 0 (popped)
#define PM_POP_D     0.58f       // a little too far, once
#define PM_POP_V     -6.0f       // its first speed, 1/s
#define PM_AHEAD_MS  16          // the pop's first frame already moves
#define PM_STILL_PX  8           // it gives (again) once it moved less than this in 0.2 s ...
#define PM_DRAG_PX   28          // ... and goes back as it moves this far (the furthest push shifted 15)
typedef struct { float e, v; int to; bool off; } pm_t;   // all zero as a press begins
int pm_rests(float shift_px);                      // moved in the last 0.2 s: 1 still, 0 can't say, -1 it drags
// How far a finger presses, thousandths: by its signal (0: none read yet), or by how close it is to a push (near, thousandths). firm: the
// signal that pops as it lands, 0: PM_FIRM
int pm_pressed(int signal, int near, int firm);
// pressed: pm_pressed, 0: no finger, or it isn't allowed; rests: pm_rests. e: 0 (as it was) to 1 (pressed all the way)
float pm_step(pm_t *m, int pressed, int dt_ms, int rests);
float pm_size(float e, float most);                // ... as a size of 1. most: how small the thing gets, pressed all the way
