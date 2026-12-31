#include "face_watch_logic.h"

int face_wd_step(face_wd_t *w, bool eligible, bool app_closed, int64_t now_ms, int64_t last_frame_ms)
{
    if (app_closed) { w->stopped = false; w->n = 0; }   // an app closed: three fresh tries
    if (!eligible) { w->watching = false; return FACE_WD_WAIT; }
    if (!w->watching) { w->watching = true; w->since_ms = now_ms; }
    int64_t from = last_frame_ms > w->since_ms ? last_frame_ms : w->since_ms;
    if (now_ms - from < FACE_WD_MS || w->stopped) return FACE_WD_WAIT;
    if (w->n && now_ms - w->fired_ms[w->n - 1] < FACE_WD_GAP_MS) return FACE_WD_WAIT;
    int k = 0;   // only the fires inside the window count
    for (int i = 0; i < w->n; i++)
        if (now_ms - w->fired_ms[i] < FACE_WD_WINDOW_MS) w->fired_ms[k++] = w->fired_ms[i];
    w->n = k;
    if (w->n == FACE_WD_MAX) {   // (never: the third fire stops it; kept safe)
        w->stopped = true;
        return FACE_WD_WAIT;
    }
    w->fired_ms[w->n++] = now_ms;
    if (w->n < FACE_WD_MAX) return FACE_WD_FIRE;
    w->stopped = true;
    return FACE_WD_FIRE_LAST;
}

const char *face_wd_reason(bool frames_out, bool rebuild_failed, bool no_file, bool read_failing)
{
    if (rebuild_failed) return "no room for frames";
    if (frames_out) return "frames lent";
    if (no_file) return "file won't open";
    if (read_failing) return "frames won't read";
    return "no frame shown";
}

int face_stuck_step(face_stuck_t *w, bool awake, int64_t now_ms, int64_t round_ms)
{
    if (!round_ms) return 0;   // not started
    if (!awake) { w->since_ms = 0; return 0; }   // asleep: its rounds may stop; counted from the wake
    if (!w->since_ms) w->since_ms = now_ms;
    int64_t from = round_ms > w->since_ms ? round_ms : w->since_ms;
    if (now_ms - from < FACE_STUCK_MS) {
        if (!w->said_ms || round_ms <= w->said_ms) return 0;
        w->said_ms = 0;
        return 2;
    }
    if (w->said_ms && now_ms - w->said_ms < FACE_STUCK_AGAIN_MS) return 0;
    w->said_ms = now_ms;
    return 1;
}
