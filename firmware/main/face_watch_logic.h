// face_watch_logic.h: home never stays without its face (27 Dec, 14:42 on de8f9f77: Music closed with PSRAM at 30 KB,
// the face got no frame and home stayed blank; the room came back ~20 s later and the face never tried again). The
// face tries again every FACE_RETRY_MS, making room each time (at most every FACE_COMPACT_MS); and a watchdog: home
// settled with no face picture for FACE_WD_MS logs why ("face watchdog: ...") and reloads it, again every FACE_WD_MS
// while it's missing. Pure logic, host-tested (tests/host/test_face_watch.py).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define FACE_WD_MS      3000
#define FACE_RETRY_MS   250
#define FACE_COMPACT_MS 1000

// missing: home settled (nothing over it, not held, not lent) and no face picture. *since: when it went missing
// (0: not missing), kept here. True: fire now (and *fired is set).
bool face_wd_due(bool missing, int64_t now_ms, int64_t *since_ms, int64_t *fired_ms);
// why the face isn't there, for the log line
const char *face_wd_reason(bool frames_out, bool rebuild_failed, bool no_file, bool read_failing);
