// haptic_bus_logic.c: see haptic_bus_logic.h
#include "haptic_bus_logic.h"

int hb_recover(const hb_recover_ops_t *o)
{
    o->reset(o->ctx);   // whatever it says, the chip's answer decides
    if (!o->probe(o->ctx)) return HB_REC_RESET;
    if (!o->rebuild(o->ctx) && !o->probe(o->ctx)) return HB_REC_REBUILT;
    return HB_REC_NONE;
}

void hb_retry_down(hb_retry_t *r, int64_t now_ms)
{
    if (r->down) { r->last_ms = now_ms; return; }   // (failed again while down: the wait starts again)
    r->down = true;
    r->last_ms = now_ms;
    r->tries = 0;
}

bool hb_retry_due(hb_retry_t *r, int64_t now_ms)
{
    if (!r->down || now_ms - r->last_ms < HB_RETRY_MS) return false;
    r->last_ms = now_ms;
    r->tries++;
    return true;
}

int hb_retry_done(hb_retry_t *r, bool back)
{
    int n = r->tries;
    if (back) { r->down = false; r->tries = 0; }
    return n;
}

int hp_boot_gap_ms(int n)
{
    static const int gap[HP_BOOT_TRIES + 1] = { 0, 0, 300, 700, 1000, 2000, 3000, 3000 };   // ~10 s in all
    return n >= 2 && n <= HP_BOOT_TRIES ? gap[n] : -1;
}

int hp_boot_run(const hp_boot_ops_t *o, int first)
{
    for (int n = first < 2 ? 2 : first; n <= HP_BOOT_TRIES; n++) {
        o->wait(o->ctx, hp_boot_gap_ms(n));
        if (o->probe(o->ctx, n) == 0) return n;
    }
    return 0;
}

void hp_late_arm(hp_late_t *l, int64_t now_ms)
{
    l->armed = true;
    l->last_ms = now_ms;   // the boot window's last try counts as the last look
    l->hour_ms = now_ms;
    l->in_hour = 0;
}

bool hp_late_due(hp_late_t *l, int64_t now_ms)
{
    if (!l->armed || now_ms - l->last_ms < HP_LATE_GAP_MS) return false;
    if (now_ms - l->hour_ms >= 3600000) { l->hour_ms = now_ms; l->in_hour = 0; }
    if (l->in_hour >= HP_LATE_PER_HOUR) return false;
    l->in_hour++;
    l->total++;
    l->last_ms = now_ms;
    return true;
}

int hp_clear_next(int pulses, int sda, int scl)
{
    if (!scl) return HP_CLEAR_STUCK;
    if (sda || pulses >= HP_CLEAR_MAX) return HP_CLEAR_DONE;
    return HP_CLEAR_PULSE;
}
