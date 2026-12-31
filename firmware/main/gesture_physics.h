// iOS-style gesture physics, after Apple's "Designing Fluid Interfaces":
// velocity from the last ~70 ms of the finger, projection of where a flick
// would come to rest, rubber banding past the limits, and a damped spring
// that starts with the finger's velocity (no jump on release).
#pragma once
#include <stdbool.h>
#include <stdint.h>

// ---- finger velocity (px per ms), from a short window of samples
typedef struct {
    int32_t pos[8];
    uint32_t t[8];
    int n, head;
} gp_tracker_t;

void gp_track_reset(gp_tracker_t *tr);
void gp_track(gp_tracker_t *tr, uint32_t t_ms, int32_t pos);
float gp_velocity(const gp_tracker_t *tr);   // px/ms over the last ~70 ms

// Where a flick at v px/ms would stop with UIScrollView "normal" deceleration
// (0.998 per ms): pos + v * r / (1 - r).
float gp_project(float pos, float v_px_ms);

// Past a limit by x px, on a dimension of d px: (1 - 1/(x*0.55/d + 1)) * d
float gp_rubber(float x, float d);

// ---- spring: moves one value to a target, then calls done
typedef void (*gp_apply_cb)(void *obj, int32_t value);
typedef void (*gp_done_cb)(void *obj);

// Start (or retarget) the spring that drives obj. response is seconds per
// oscillation (~0.4), damping 0..1 (0.85: settles with a hint of overshoot).
void gp_spring(void *obj, gp_apply_cb apply, gp_done_cb done,
               float from, float to, float v_px_ms, float response, float damping);
// Right after gp_spring: it's this far along already, so the very next frame moves (what asked for it was felt at once)
void gp_spring_ahead(int ms);
// Right after gp_spring: its target is out of sight, so it's done as it gets there. The bounce past it was never seen, and
// all that waits for the end stood still for it (29 Dec: Alerts gone after ~0.2 s, the pal held for 0.3 s more)
void gp_spring_leaves(void *obj);
void gp_spring_stop(void *obj);        // stop where it is (no done callback)
bool gp_spring_running(void *obj);
bool gp_spring_any(void);              // something is on its way
