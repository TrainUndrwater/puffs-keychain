// ota_inuse_logic.h: an install is turned down while Puffs is in use (26 Dec), with the reason, which
// tools/puffs_ota.py prints before it stops (no retry: the bridge offers a build once). In use: a touch, press,
// raise or ask in the last 2 minutes; a call or a talk/recording; a camera clip playing; Music open on an awake
// screen. Music left open on a resting screen (the Z's or the dot, no touch for 2 min) isn't in use: that is
// the case ota.c's rest_close_for_room closes for room once the pull has started (its retry is inside the pull,
// never a new offer). Pure logic, host-tested (tests/host/test_ota_inuse.py).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OTA_INUSE_TOUCH_MS (2 * 60 * 1000)   // the same 2 min as OTA_REST_IDLE_MS
#define OTA_INUSE_CODE 409                   // in the "refused" report: the tool shows it with the reason

// NULL: free, the pull may start. Else buf, holding a short reason ("in use: touched 40 s ago").
const char *ota_in_use(char *buf, size_t n, int64_t idle_ms, bool screen_awake, bool music_open, bool live_busy,
                       bool talk_busy, bool clip_playing);
