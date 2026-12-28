// motion_carry_logic.h: is Puffs being carried (27 Dec: carried upstairs at -82 dBm, it never looked for the nearer
// access point). Walking shows as a steady run of jolts in |a|, a step every 0.3-1.3 s; a tap is one jolt, turning
// Puffs in the hand barely moves |a| (gravity only changes direction). Fed from the raise-to-wake burst's own samples
// (motion.c), so no new sensor polling. Pure logic, host-tested (tests/host/test_wifi_moving.py).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define CARRY_JOLT_MG     150    // |a| this far from 1 g: a step's jolt
#define CARRY_CALM_MG     80     // back under this: the jolt is over (the next one is a new step)
#define CARRY_STEP_MIN_MS 250    // a second jolt sooner than this is the same step ringing
#define CARRY_STEP_MAX_MS 1300   // a gap longer than this: the run of steps starts over
#define CARRY_STEPS       5      // this many steps in a row: carried (a few seconds of walking)
#define CARRY_END_MS      2500   // no step for this long: no longer carried

typedef struct {
    int64_t last_step;   // ms of the last step (0: none)
    int run;             // steps in a row
    bool in_jolt;
    bool carried;        // the run reached CARRY_STEPS (and hasn't ended)
    int64_t ended;       // when the last carried spell ended (0: none yet)
} carry_t;

// one accelerometer sample: |a| in mg at now_ms
void carry_sample(carry_t *c, int mag_mg, int64_t now_ms);
// carried now? Ends the spell (sets c->ended) once no step came for CARRY_END_MS. Any task, any time.
bool carry_now(carry_t *c, int64_t now_ms);
