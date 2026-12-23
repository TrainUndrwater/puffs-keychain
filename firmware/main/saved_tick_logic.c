#include "saved_tick_logic.h"

tick_act_t saved_tick_when(const tick_when_t *w)
{
    if (w->quiet || !w->awake || w->age_ms > TICK_WAIT_MS) return TICK_DROP;
    if (w->talking || w->call) return TICK_WAIT;
    return TICK_SHOW;
}
