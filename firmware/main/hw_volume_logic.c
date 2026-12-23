// hw_volume_logic.c: which press is a volume press, when it steps, and to what (hw_volume_logic.h)
#include "hw_volume_logic.h"

int hwvol_next(int cur, int dir)
{
    if (cur < HWVOL_MIN) cur = HWVOL_MIN;
    if (cur > HWVOL_MAX) cur = HWVOL_MAX;
    // to the next mark: 45 goes to 50 up and 40 down; 50 to 60 and 40
    int v = dir > 0 ? (cur / HWVOL_STEP + 1) * HWVOL_STEP : ((cur + HWVOL_STEP - 1) / HWVOL_STEP - 1) * HWVOL_STEP;
    return v < HWVOL_MIN ? HWVOL_MIN : v > HWVOL_MAX ? HWVOL_MAX : v;
}

static mv_act_t one(mv_btn_t *b, bool down, bool here, int64_t now, mv_act_t step, bool power_hold, bool *pass)
{
    mv_act_t a = MV_NONE;
    if (down && !b->prev) {   // a new press: a volume press only if Messages is on top as it begins
        b->owned = here;
        b->stepped = b->undone = false;
        b->t0 = now;
        b->next = HWVOL_PRESS_MS;
    }
    if (down && b->owned && !b->undone) {
        int64_t held = now - b->t0;
        if (power_hold && held >= HWVOL_POWER_HOLD_MS) {
            b->undone = true;   // the power chip's hold, not a ramp
            if (b->stepped) a = MV_UNDO;
        } else if (held >= b->next) {
            a = step;
            b->next = b->stepped ? b->next + HWVOL_REPEAT_MS : HWVOL_REPEAT_FIRST_MS;
            if (b->next <= held) b->next = held + HWVOL_REPEAT_MS;   // a slow look (the light dot): no burst to catch up
            b->stepped = true;
        }
    } else if (!down && b->prev && b->owned) {
        if (b->stepped && !b->undone) a = MV_DONE;   // let go: the level is kept
        b->owned = false;
    }
    *pass = down && !b->owned;
    b->prev = down;
    return a;
}

void hwvol_poll(hwvol_t *s, bool top, bool bot, bool here, int64_t now, mv_act_t *top_act, mv_act_t *bot_act,
                 bool *pass_top, bool *pass_bot)
{
    *top_act = one(&s->top, top, here, now, MV_UP, true, pass_top);
    *bot_act = one(&s->bot, bot, here, now, MV_DOWN, false, pass_bot);
}
