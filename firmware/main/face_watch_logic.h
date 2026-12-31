// face_watch_logic.h: home never stays without its face (27 Dec on de8f9f77: Music closed with PSRAM at 30 KB,
// the face got no frame and home stayed blank; the room came back ~20 s later and the face never tried again). The
// face tries again every FACE_RETRY_MS, making room each time (at most every FACE_COMPACT_MS); and the face watch
// below (face_wd_step). Pure logic, host-tested (tests/host/test_face_watch.py).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define FACE_WD_MS      3000
#define FACE_RETRY_MS   250
#define FACE_COMPACT_MS 1000

// The face watch, rewritten for the arena (28 Dec; the pre-arena stuck-hold watchdog, 5ae9e621 on buzz-ladder, gave
// lends back itself). Fires only when nothing borrows the face: home settled (no panel, app or sheet, nothing moving,
// no hold), NO arena lend (sprites' holders, the one-block lend, the Pals picker), no install, call, recording,
// clip/camera or Music; and no face frame shown for FACE_WD_MS. Then the face's own frame pair is taken back (any
// stale lend state ended) and the face reloaded: "face watch: <reason> — reloaded". At most once per FACE_WD_GAP_MS;
// FACE_WD_MAX fires inside FACE_WD_WINDOW_MS: logged, and no more tries until an app next closes.
#define FACE_WD_GAP_MS    30000
#define FACE_WD_WINDOW_MS 300000
#define FACE_WD_MAX       3
enum { FACE_WD_WAIT = 0, FACE_WD_FIRE = 1, FACE_WD_FIRE_LAST = 2 };   // FIRE_LAST: fire, then stopped
typedef struct { bool watching, stopped; int64_t since_ms; int n; int64_t fired_ms[FACE_WD_MAX]; } face_wd_t;
// eligible: every rule above but the frame clock; app_closed: an app closed since the last step (ends a stop);
// last_frame_ms: the last face frame shown (0: none yet). Counted from the later of it and eligibility starting.
int face_wd_step(face_wd_t *w, bool eligible, bool app_closed, int64_t now_ms, int64_t last_frame_ms);
// why the face isn't there, for the log line
const char *face_wd_reason(bool frames_out, bool rebuild_failed, bool no_file, bool read_failing);

// The face's task itself stuck (31 Dec: in its own lock for an hour, unseen: reloads only ask that task). Its loop comes
// round at least once a second, held or not; FACE_STUCK_MS without a round while the screen is awake: 1, one line; then
// again every FACE_STUCK_AGAIN_MS; 2 when it comes round after all. Only said, nothing restarted
#define FACE_STUCK_MS       10000
#define FACE_STUCK_AGAIN_MS 600000
typedef struct { int64_t since_ms, said_ms; } face_stuck_t;
int face_stuck_step(face_stuck_t *w, bool awake, int64_t now_ms, int64_t round_ms);
