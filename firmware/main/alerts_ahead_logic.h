// The Alerts list built ahead on an idle home (no LVGL), decided here and tested on the host (26 Dec: 7 of 32
// pulls under 20 fps, all "live (no room for its picture)" with the list built at the pull, 148-218 ms).
#pragma once
#include <stdbool.h>

// Ready: a pull's list_open keeps the list as it is (the same rule, list_refill_needed for page 3).
// sig_same: alerts_sig() == the sig at its last fill (and it was filled as Alerts); grad: the gradient
// will be under it at the pull.
bool alerts_list_ready(bool stale, int filled_page, bool sig_same, bool filled_grad, bool grad, long long age_ms);

#define AHEAD_IDLE_MS 1000     // home untouched this long (the pal pauses once, for the build)
#define AHEAD_GAP_MS  1000     // at most one try ahead this often (a guard: a fill makes it ready)
#define AHEAD_FLOOR   (300 * 1024)   // PSRAM left free, else LVGL's small pieces go to internal RAM
typedef struct {
    bool home_free;      // on home, nothing of Alerts showing
    bool busy;           // a voice ask, a call, the camera player, a camera alert (warm_busy)
    bool pulling;        // a pull under way
    bool warm;           // the made-ahead picture held, or its list step done (it fills the list itself)
    bool ready;          // alerts_list_ready
    long long idle_ms;   // since the last touch
    long long since_ms;  // since the last build ahead (or < 0: none yet)
    long long psram_free;
} ahead_t;
// Build the list (hidden, no picture, no baked words) now?
bool alerts_ahead_fill(const ahead_t *a);

// The warm picture waits for room (26 Dec 21:07:48: made as Music closed, just after the face took its frames back,
// leaving PSRAM free 63 KB, largest 51 KB). Made only when the face has its frames (lent to none: Music, Gallery, the
// camera) and at least WARM_LEFT_FLOOR of PSRAM stays free after it. room_free: bigbuf_room's free (the heap's free
// and the pool's spare blocks); held: the picture's block is already taken (counted out of room_free already).
#define WARM_PIC_BYTES   ((long long)466 * 466 * 2)
#define WARM_LEFT_FLOOR  (300 * 1024)
enum { WARM_PIC_GO = 0, WARM_PIC_LENT = 1, WARM_PIC_ROOM = 2 };
int alerts_warm_pic(unsigned lent_to, bool frames_out, long long room_free, bool held);
