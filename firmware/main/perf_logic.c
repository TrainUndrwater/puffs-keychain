#include "perf_logic.h"
#include <stdio.h>
#include <string.h>

void perf_stats_reset(perf_stats_t *s, int64_t now)
{
    memset(s, 0, sizeof(*s));
    s->t0 = now;
    s->int_min = UINT32_MAX;
}

void perf_stats_render_start(perf_stats_t *s, int64_t now) { s->r0 = now; }

void perf_stats_render_ready(perf_stats_t *s, int64_t now, uint32_t int_free)
{
    if (!s->r0) return;   // a frame that began before the meter did
    int32_t r = (int32_t)(now - s->r0);
    s->r0 = 0;
    s->rsum += r;
    if (r > s->rmax) s->rmax = r;
    if (r > 33000) s->r33++;
    if (r > 50000) s->r50++;
    if (s->last) {
        int32_t g = (int32_t)(now - s->last);
        if (g > s->gmax) s->gmax = g;
        if (g > 33000) s->g33++;
        if (g > 50000) s->g50++;
    } else s->first = now;
    s->last = now;
    s->frames++;
    if (int_free < s->int_min) s->int_min = int_free;
}

void perf_stats_flush(perf_stats_t *s, int64_t us) { s->flush_sum += us; }

int perf_stats_json(const perf_stats_t *s, const char *name, int span_ms, int cmd_ms, char *out, int cap)
{
    // fps over the stretch that actually moved (first frame to last), not the whole window:
    // a swipe that settles early is not a slow swipe
    double active = s->frames > 1 ? (s->last - s->first) / 1e6 : 0;
    double fps = active > 0 ? (s->frames - 1) / active : 0;
    return snprintf(out, cap,
        "{\"k\":\"meter\",\"name\":\"%s\",\"span_ms\":%d,\"cmd_ms\":%d,\"frames\":%d,\"fps\":%.1f,\"active_ms\":%d,"
        "\"first_ms\":%d,\"ravg\":%.1f,\"rmax\":%.1f,\"r33\":%d,\"r50\":%d,\"g33\":%d,\"g50\":%d,\"gmax\":%.1f,"
        "\"flush\":%.1f,\"int_min\":%u}",
        name, span_ms, cmd_ms, (int)s->frames, fps, (int)(active * 1000),
        s->first ? (int)((s->first - s->t0) / 1000) : -1,
        s->frames ? s->rsum / 1000.0 / s->frames : 0.0, s->rmax / 1000.0, (int)s->r33, (int)s->r50,
        (int)s->g33, (int)s->g50, s->gmax / 1000.0,
        s->frames ? s->flush_sum / 1000.0 / s->frames : 0.0,
        s->int_min == UINT32_MAX ? 0u : (unsigned)s->int_min);
}
