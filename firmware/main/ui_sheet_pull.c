// ui_sheet_pull.c: see ui_sheet_pull.h
#include "ui_touch_tick.h"
#include "ui_sheet_pull.h"
#include "ui_drag.h"
#include "ui_press.h"
#include "ui_fps.h"

#define SHEETS_MAX 4
static const ui_sheet_pull_t *s_sheets[SHEETS_MAX], *s_on;   // s_on: the one deciding, or with the finger
static int s_n, s_mode;   // 0 up, 1 deciding, 2 ours, -1 not ours till it lifts
static lv_point_t s_p0;
static ui_drag_t s_g;

static void tick(lv_timer_t *t)
{
    (void)t;
    lv_indev_t *in = lv_indev_get_next(NULL);
    while (in && lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) in = lv_indev_get_next(in);
    if (!in) return;
    if (lv_indev_get_state(in) != LV_INDEV_STATE_PRESSED) {
        if (s_mode == 2) {
            float v = ui_drag_velocity(&s_g);
            s_on->end(ui_drag_past_half((float)(s_g.d * s_on->dir), v * s_on->dir, 2.0f * 466 / s_on->frac), v);
        }
        s_mode = 0;
        ui_touch_tick_idle(t);   // till the next press
        return;
    }
    if (s_mode == -1) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (s_mode == 0) {
        if (!ui_fps_down_point(&s_p0)) s_p0 = p;   // where it landed, not where this tick first saw it
        s_mode = -1;
        for (int i = 0; i < s_n; i++) if (s_sheets[i]->can(s_p0)) { s_on = s_sheets[i]; s_mode = 1; break; }
        return;
    }
    if (s_mode == 1) {
        int dx = p.x - s_p0.x, d = (p.y - s_p0.y) * s_on->dir;
        if (LV_ABS(dx) < 8 && LV_ABS(d) < 8) return;   // still a tap
        if (d > LV_ABS(dx) && d < s_on->slack) return;   // a finger that rests on something wanders: the sheet stays put
        if (d <= LV_ABS(dx) || !s_on->can(s_p0)) { s_mode = -1; return; }   // sideways, the other way, or it went meanwhile
        s_mode = 2;
        ui_press_cancel();
        lv_indev_reset(in, NULL);
        lv_indev_wait_release(in);
        ui_drag_begin(&s_g, s_p0.y);
        s_on->begin();
    }
    int32_t y = ui_drag_move(&s_g, p.y);
    y -= s_on->slack * s_on->dir;
    s_on->move(y * s_on->dir > 0 ? y : 0);
}

void ui_sheet_pull_add(const ui_sheet_pull_t *s)
{
    for (int i = 0; i < s_n; i++) if (s_sheets[i] == s) return;
    if (s_n < SHEETS_MAX) s_sheets[s_n++] = s;
    if (s_n == 1) ui_touch_tick_create(tick, NULL);   // 10 ms while a finger is down
}
