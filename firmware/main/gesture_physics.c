// gesture_physics.c: iOS-style gesture physics, after Apple's "Designing Fluid Interfaces":
// (the header, gesture_physics.h, describes how it is used)
#include "gesture_physics.h"
#include <math.h>
#include <string.h>
#include "lvgl.h"

// ------------------------------------------------------------- velocity

void gp_track_reset(gp_tracker_t *tr) { memset(tr, 0, sizeof(*tr)); }

void gp_track(gp_tracker_t *tr, uint32_t t_ms, int32_t pos)
{
    tr->head = (tr->head + 1) % 8;
    tr->pos[tr->head] = pos;
    tr->t[tr->head] = t_ms;
    if (tr->n < 8) tr->n++;
}

float gp_velocity(const gp_tracker_t *tr)
{
    if (tr->n < 2) return 0;
    uint32_t t1 = tr->t[tr->head];
    int i = tr->head, k = 1, oldest = tr->head;
    // the oldest sample still inside the window (70 ms)
    for (; k < tr->n; k++) {
        int j = (tr->head - k + 8) % 8;
        if (t1 - tr->t[j] > 70) break;
        oldest = j;
    }
    if (oldest == i) oldest = (tr->head - 1 + 8) % 8;   // at least two samples
    uint32_t dt = t1 - tr->t[oldest];
    return dt ? (float)(tr->pos[i] - tr->pos[oldest]) / (float)dt : 0;
}

float gp_project(float pos, float v)
{
    const float r = 0.998f;
    return pos + v * r / (1.0f - r);
}

float gp_rubber(float x, float d)
{
    if (x <= 0 || d <= 0) return 0;
    return (1.0f - 1.0f / (x * 0.55f / d + 1.0f)) * d;
}

// --------------------------------------------------------------- spring
//
// A few springs at most run at once (a panel, a sheet). Each steps on one
// LVGL timer at the display rate with a fixed 4 ms substep, so it behaves the
// same whatever the frame time.

#define SPRINGS 4
#define GONE_PX 10.0f                    // the last rows are a sliver at the round glass' rim, and a flick crawls over them for 0.1 s
typedef struct {
    void *obj;
    gp_apply_cb apply;
    gp_done_cb done;
    float x, v, to;      // px, px/s
    float k, c;          // stiffness, damping (unit mass)
    int32_t last;
    int leaves;          // gp_spring_leaves: 1 going up in value, -1 down; 0: it settles
} spring_t;
static spring_t s_spring[SPRINGS];
static lv_timer_t *s_timer;
static uint32_t s_last_tick;

static void step_all(lv_timer_t *t)
{
    uint32_t now = lv_tick_get();
    float dt = (now - s_last_tick) / 1000.0f;
    s_last_tick = now;
    if (dt > 0.05f) dt = 0.05f;   // a long frame: don't explode
    bool any = false;
    for (int i = 0; i < SPRINGS; i++) {
        spring_t *s = &s_spring[i];
        if (!s->obj) continue;
        for (float left = dt; left > 0; left -= 0.004f) {
            float h = left < 0.004f ? left : 0.004f;
            float a = -s->k * (s->x - s->to) - s->c * s->v;   // semi-implicit Euler
            s->v += a * h;
            s->x += s->v * h;
        }
        bool settled = fabsf(s->x - s->to) < 0.5f && fabsf(s->v) < 20.0f;
        if (s->leaves && (s->x - s->to) * s->leaves > -GONE_PX) settled = true;   // out of sight: nothing left to see
        int32_t v = settled ? (int32_t)lrintf(s->to) : (int32_t)lrintf(s->x);
        if (v != s->last) { s->apply(s->obj, v); s->last = v; }
        if (settled) {
            void *obj = s->obj;
            gp_done_cb done = s->done;
            s->obj = NULL;
            if (done) done(obj);
        } else {
            any = true;
        }
    }
    if (!any) lv_timer_pause(t);
}

static spring_t *find(void *obj)
{
    for (int i = 0; i < SPRINGS; i++) if (s_spring[i].obj == obj) return &s_spring[i];
    return NULL;
}

void gp_spring(void *obj, gp_apply_cb apply, gp_done_cb done,
               float from, float to, float v_px_ms, float response, float damping)
{
    spring_t *s = find(obj);
    if (!s) s = find(NULL);
    if (!s) s = &s_spring[0];   // all busy: take the first
    float w = 2.0f * (float)M_PI / response;
    *s = (spring_t){ .obj = obj, .apply = apply, .done = done, .x = from, .v = v_px_ms * 1000.0f, .to = to,
                     .k = w * w, .c = 2.0f * damping * w, .last = INT32_MIN };
    if (!s_timer) s_timer = lv_timer_create(step_all, 8, NULL);
    s_last_tick = lv_tick_get();
    lv_timer_resume(s_timer);
}

void gp_spring_ahead(int ms)
{
    if (!s_timer) return;
    s_last_tick -= (uint32_t)ms;
    lv_timer_ready(s_timer);
}
void gp_spring_leaves(void *obj)
{
    spring_t *s = find(obj);
    if (s && obj) s->leaves = s->to > s->x ? 1 : -1;
}
void gp_spring_stop(void *obj)
{
    spring_t *s = find(obj);
    if (s) s->obj = NULL;
}

bool gp_spring_any(void)
{
    for (int i = 0; i < SPRINGS; i++) if (s_spring[i].obj) return true;
    return false;
}
bool gp_spring_running(void *obj) { return obj && find(obj) != NULL; }
