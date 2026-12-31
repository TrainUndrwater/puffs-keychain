#include "alerts_clear_logic.h"

bool aclear_all_pill(int waiting, bool on) { return waiting >= 2 && !on; }
int aclear_other(int waiting, bool on, bool all_pill_seen) { return waiting >= 2 && !on && !all_pill_seen ? waiting : 0; }
void aclear_tap(aclear_t *s, int64_t now, int64_t at, bool send)
{
    s->on = true;
    s->send = send && at > 0;
    s->at = at;
    aclear_shown(s, now);   // (if the flight never ends: the same 6 s, from the tap)
}
void aclear_shown(aclear_t *s, int64_t now) { s->until = now + ACLEAR_UNDO_MS; }
bool aclear_due(const aclear_t *s, int64_t now, bool open, bool talk, bool awake)
{
    return s->on && (now >= s->until || !open || talk || !awake);
}
bool aclear_end(aclear_t *s, bool undo)
{
    if (!s->on) return false;
    s->on = false;
    if (undo || !s->send) return undo;
    if (s->at > s->pending) s->pending = s->at;   // an unsent one before it is in this one
    s->try_at = 0;
    s->refused = 0;
    return false;
}
bool aclear_holds_list(const aclear_t *s) { return s->on || s->pending; }
bool aclear_send_now(const aclear_t *s, int64_t now) { return s->pending && now >= s->try_at; }
bool aclear_answer(aclear_t *s, int64_t at, int status, int64_t now)
{
    if (s->pending != at) return false;   // tapped again meanwhile: that one still goes
    if (status == 200 || (status && ++s->refused >= ACLEAR_REFUSED)) { s->pending = 0; return true; }
    s->try_at = now + ACLEAR_RETRY_MS;
    return false;
}
