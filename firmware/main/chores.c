// chores.c: see chores.h
#include "chores.h"
#include <stdatomic.h>
#include "app.h"
#include "live.h"
#include "nav.h"
#include "talk.h"

static atomic_bool s_on;
bool chore_begin(void) { return chore_begin_after(CHORE_STILL_MS); }
bool chore_begin_after(int still_ms)
{
    if (app_idle_ms() < still_ms || talk_busy() || live_busy() || !nav_still()) return false;
    return !atomic_exchange(&s_on, true);
}
void chore_end(void) { atomic_store(&s_on, false); }
