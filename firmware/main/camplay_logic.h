// camplay_logic.h: the camera clip player's pure rules (camplay.c), compiled on the host too.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// n pixels of RGB888 (the JPEG decoder's block) packed into RGB565 as LVGL draws it. Four at a time with
// word loads and stores when both ends are word aligned; byte by byte otherwise. Same pixels either way.
void camplay_pack565(const uint8_t *rgb, uint16_t *out, int n);

// The clip player's next step (camplay.c's task on core 1, which reads frames off the SD card and decodes them):
// 0 = fetch the next frame now, -1 = sleep until poked, else the ms to wait. Never 0 unless a frame is due,
// so it never spins. worker: the watch worker has this pass (the still, raw frames, or frames from the Mac).
// ready: a frame still waits for the screen. behind: the next frame isn't on the card yet (it's downloading).
#define CAMPLAY_STEP_SLEEP (-1)
// Is reading a frame ahead worth it? In a talk the reader (core 0) comes last, and the player stood waiting for it: 340-400 ms
// a frame, 1.0-1.4 fps (29 Dec). Two late ones, and the next frames are read by the player itself; then it's tried again.
#define CAMPLAY_AHEAD_LATE_MS 40     // the player stood this long for it: late
#define CAMPLAY_AHEAD_SKIP    24     // frames read without it after two late ones
typedef struct { int late, skip; } camplay_ahead_t;   // zeroed for each clip
void camplay_ahead_was(camplay_ahead_t *a, int waited_ms);   // a frame that was read ahead: how long the player stood for it
bool camplay_ahead_ask(camplay_ahead_t *a);                  // once a frame: read the next one ahead?
int camplay_next_step(bool on, bool worker, bool held, bool ready, bool talk_holds, bool behind, long long due_in_ms);

// A clip still downloading: may it start? Only once it can go on without standing still (31 Dec: it started on its first
// frame, then showed each as it came, 1.8-3 fps). have of total frames are on the card, got of them came in spent_ms.
// Never held back longer than CAMPLAY_GO_MAX_MS: a slow Wi-Fi plays what it can.
#define CAMPLAY_GO_FRAME_MS 150    // what one frame takes from the card (decode 117-130 ms and the card)
#define CAMPLAY_GO_MAX_MS   3000
bool camplay_go(int have, int total, int got, int spent_ms);

// The player's own JPEG buffer for a frame of len bytes: rounded up to 16 KB, at least 48 KB (one size for a
// whole clip, as a rule), never over max. 0 if len won't fit at all.
int camplay_jpg_cap(int len, int max);

// One line a clip (use_log, under 112 characters): where a frame's time went, averaged over the frames
// fetched, and the rate they reached the glass. frames: fetched; *_ms: summed over them; shown over span_ms.
int camplay_time_line(char *out, size_t cap, int frames, int fetch_ms, int decode_ms, int lock_ms, int shown, int span_ms);

// A full clip whose still holds its first buffer waits this long for the second (the pal's frames going in player
// mode); past it, one buffer plays it rather than never (22 Dec: PSRAM in pieces after a call, 5 tries, no clip)
#define CAMPLAY_PAIR_WAIT_MS 800
bool camplay_pair_gives_up(int waited_ms);
// Waiting is for nothing once the pal has let its frames go (or isn't there): no more room is coming, so the still's
// buffer alone plays it at once
bool camplay_pair_futile(bool pal_active, bool pal_released);
