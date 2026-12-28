#include "alerts_ahead_logic.h"
#include "drag_logic.h"

bool alerts_list_ready(bool stale, int filled_page, bool sig_same, bool filled_grad, bool grad, long long age_ms)
{
    bool same = sig_same && filled_page == 3;   // as watch.c list_same(3)
    return !list_refill_needed(stale && !same, filled_page, 3, filled_grad, grad, same ? 0 : age_ms);
}

bool alerts_ahead_fill(const ahead_t *a)
{
    if (!a->home_free || a->busy || a->pulling || a->warm || a->ready) return false;
    if (a->idle_ms < AHEAD_IDLE_MS) return false;
    if (a->since_ms >= 0 && a->since_ms < AHEAD_GAP_MS) return false;
    return a->psram_free >= AHEAD_FLOOR;
}

int alerts_warm_pic(unsigned lent_to, bool frames_out, long long room_free, bool held)
{
    if (lent_to || frames_out) return WARM_PIC_LENT;
    long long left = room_free - (held ? 0 : WARM_PIC_BYTES);
    return left >= WARM_LEFT_FLOOR ? WARM_PIC_GO : WARM_PIC_ROOM;
}
