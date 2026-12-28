#include "face_watch_logic.h"

bool face_wd_due(bool missing, int64_t now_ms, int64_t *since_ms, int64_t *fired_ms)
{
    if (!missing) { *since_ms = 0; *fired_ms = 0; return false; }
    if (!*since_ms) *since_ms = now_ms;
    if (now_ms - *since_ms < FACE_WD_MS) return false;
    if (*fired_ms && now_ms - *fired_ms < FACE_WD_MS) return false;
    *fired_ms = now_ms;
    return true;
}

const char *face_wd_reason(bool frames_out, bool rebuild_failed, bool no_file, bool read_failing)
{
    if (rebuild_failed) return "no room for frames";
    if (frames_out) return "frames lent";
    if (no_file) return "file won't open";
    if (read_failing) return "frames won't read";
    return "no frame shown";
}
