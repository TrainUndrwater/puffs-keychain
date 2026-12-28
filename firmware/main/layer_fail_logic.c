#include "layer_fail_logic.h"

int layer_fail_step(layer_fail_t *s, int64_t now_ms)
{
    s->misses++;
    if (s->dropped_at >= 0 && now_ms - s->dropped_at < LAYER_FAIL_LEAN_MS) {   // still short since the last drop
        s->dropped_at = now_ms;
        s->since = -1;
        s->drops++;
        return LAYER_FAIL_DROP;
    }
    if (s->since < 0) { s->since = now_ms; return LAYER_FAIL_FREE_RETRY; }
    if (now_ms - s->since >= LAYER_FAIL_GIVEUP_MS) {
        s->dropped_at = now_ms;
        s->since = -1;
        s->drops++;
        return LAYER_FAIL_DROP;
    }
    return LAYER_FAIL_WAIT;
}

void layer_fail_ok(layer_fail_t *s) { s->since = -1; }
