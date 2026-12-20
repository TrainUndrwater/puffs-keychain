#include "perf_logic.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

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

bool perf_line_to_batlog(const char *line)
{
    static const char *const keep[] = { "{\"k\":\"playermode", "{\"k\":\"camclip\"" };
    if (!line) return false;
    for (unsigned i = 0; i < sizeof(keep) / sizeof(keep[0]); i++)
        if (!strncmp(line, keep[i], strlen(keep[i]))) return true;
    return false;
}

static double json_num(const char *j, const char *key)
{
    char k[24];
    snprintf(k, sizeof(k), "\"%s\":", key);
    const char *p = strstr(j, k);
    return p ? atof(p + strlen(k)) : -1;
}

bool perf_meter_compact(const char *json, char *out, int cap)
{
    if (!json || strncmp(json, "{\"k\":\"meter\",\"name\":\"", 21)) return false;
    const char *n = json + 21, *e = strchr(n, '"');
    if (!e) return false;
    int nl = (int)(e - n) > 28 ? 28 : (int)(e - n);
    snprintf(out, cap, "st %.*s fps %.1f fr %d rmax %.0f gmax %.0f g33 %d imin %d", nl, n,
             json_num(json, "fps"), (int)json_num(json, "frames"), json_num(json, "rmax"), json_num(json, "gmax"),
             (int)json_num(json, "g33"), (int)(json_num(json, "int_min") / 1024));
    return true;
}
