#include "arena_logic.h"
#include <stdio.h>

static int bit_of(unsigned who)
{
    if (who == ARENA_ONE) return 16;
    for (int b = 0; b < 16; b++) if (who & (1u << b)) return b;
    return -1;
}
const char *arena_name(unsigned who)
{
    static const char *const N[] = { "camera clip", "Gallery", "Gallery picture", "Apps drawer", "Music", "install",
                                     "drawer icons" };
    int b = bit_of(who);
    if (b == 16) return "camera still";
    return b >= 0 && b < (int)(sizeof(N) / sizeof(N[0])) ? N[b] : "app";
}
int arena_line(arena_log_t *a, unsigned was, unsigned now, unsigned who, size_t bytes, int64_t now_ms, char *out, size_t n)
{
    int b = bit_of(who);
    if (b < 0 || !out || !n) return 0;
    int had = (was & who) != 0, has = (now & who) != 0;
    if (had == has) return 0;
    if (has) {
        a->since[b] = now_ms;
        a->timed |= 1u << b;
        if (was & ~who) snprintf(out, n, "arena: lent to %s %u KB (already lent, holders %x)", arena_name(who),
                                 (unsigned)(bytes / 1024), now);
        else snprintf(out, n, "arena: lent to %s %u KB", arena_name(who), (unsigned)(bytes / 1024));
    } else {
        long long ms = (a->timed >> b) & 1u ? now_ms - a->since[b] : -1;
        a->timed &= ~(1u << b);
        if (now) snprintf(out, n, "arena: back after %lld ms (%s; still lent, holders %x)", ms, arena_name(who), now);
        else snprintf(out, n, "arena: back after %lld ms (%s)", ms, arena_name(who));
    }
    return 1;
}
