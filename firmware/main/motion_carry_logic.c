#include "motion_carry_logic.h"

void carry_sample(carry_t *c, int mag_mg, int64_t now_ms)
{
    int d = mag_mg > 1000 ? mag_mg - 1000 : 1000 - mag_mg;
    if (c->in_jolt) {
        if (d < CARRY_CALM_MG) c->in_jolt = false;
        return;
    }
    if (d < CARRY_JOLT_MG) return;
    c->in_jolt = true;
    if (c->last_step && now_ms - c->last_step < CARRY_STEP_MIN_MS) return;   // the same step ringing
    if (!c->last_step || now_ms - c->last_step > CARRY_STEP_MAX_MS) c->run = 0;
    c->last_step = now_ms ? now_ms : 1;
    if (++c->run >= CARRY_STEPS) c->carried = true;
}

bool carry_now(carry_t *c, int64_t now_ms)
{
    if (c->carried && now_ms - c->last_step >= CARRY_END_MS) {
        c->carried = false;
        c->run = 0;
        c->ended = c->last_step + CARRY_END_MS;
    }
    return c->carried;
}
