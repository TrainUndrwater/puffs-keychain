#include "ui_drag.h"
#include "lvgl.h"
#include "drag_logic.h"
#include <math.h>

void ui_drag_begin(ui_drag_t *g, int32_t pos)
{
    gp_track_reset(&g->tr);
    g->p0 = pos;
    g->d = 0;
    gp_track(&g->tr, lv_tick_get(), pos);
}

int32_t ui_drag_move(ui_drag_t *g, int32_t pos)
{
    gp_track(&g->tr, lv_tick_get(), pos);
    g->d = pos - g->p0;
    return g->d;
}

float ui_drag_velocity(const ui_drag_t *g) { return gp_velocity(&g->tr); }
float ui_drag_rest(const ui_drag_t *g) { return gp_project((float)g->d, gp_velocity(&g->tr)); }
float ui_drag_project(float pos, float v_px_ms) { return gp_project(pos, v_px_ms); }
bool ui_drag_past_half(float pos, float v_px_ms, float d) { return gp_project(pos, v_px_ms) > d / 2; }
bool ui_drag_settle_open(float start, float pos, float v_px_ms, float d) { return drag_settle_open(start, pos, v_px_ms, d); }

int ui_drag_release(ui_drag_t *g, int32_t pos, int32_t page, int32_t min_px)
{
    ui_drag_move(g, pos);
    if (g->d < min_px && g->d > -min_px) return 0;
    float rest = ui_drag_rest(g);
    return rest > page / 2 ? 1 : rest < -page / 2 ? -1 : 0;
}

int ui_drag_edge(int32_t start_y, int32_t screen_h, int32_t edge_px)
{
    if (start_y < edge_px) return -1;
    if (start_y >= screen_h - edge_px) return 1;
    return 0;
}

// ------------------------------------------------------------------ rubber band past a list's end
// LVGL's own elastic scroll does the work (LV_OBJ_FLAG_SCROLL_ELASTIC): past an end it moves the
// list a quarter of the finger's way, then scrolls it back with a 200-400 ms ease-out. Two changes:
// while held, each step it takes past the end is re-shown on drag_rubber (half speed, stiffening);
// and the scroll back (sent with SCROLL_BEGIN, so its animation can be changed) runs
// drag_rubber_back over DRAG_RUBBER_BACK_MS.
#define LV_ELASTIC_FACTOR 4   // lv_indev_scroll.c ELASTIC_SLOWNESS_FACTOR
static lv_obj_t *s_rb_obj;
static int32_t s_rb_shown;    // px past the end now: + past the top, - past the bottom
static bool s_rb_busy;

static int32_t rb_past(lv_obj_t *o)
{
    int32_t top = lv_obj_get_scroll_top(o), bot = lv_obj_get_scroll_bottom(o);
    return top < 0 ? -top : bot < 0 ? bot : 0;
}
static int32_t rb_back_path(const lv_anim_t *a)
{
    float t = a->duration ? (float)a->act_time / (float)a->duration : 1.0f;
    return a->start_value + (int32_t)lroundf((float)(a->end_value - a->start_value) * drag_rubber_back(t));
}
static void rb_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_DELETE) { if (s_rb_obj == o) s_rb_obj = NULL; return; }
    if (code == LV_EVENT_SCROLL_BEGIN) {
        lv_anim_t *a = lv_event_get_param(e);
        if (a && rb_past(o) != 0) {   // the scroll back from past an end
            lv_anim_set_duration(a, DRAG_RUBBER_BACK_MS);
            lv_anim_set_path_cb(a, rb_back_path);
        }
        return;
    }
    if (code != LV_EVENT_SCROLL || s_rb_busy) return;
    lv_indev_t *in = lv_indev_active();
    int32_t now = rb_past(o);
    bool held = in && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED && lv_indev_get_scroll_obj(in) == o;
    if (!held || now == 0) { s_rb_obj = o; s_rb_shown = now; return; }
    int32_t prev = (s_rb_obj == o && (s_rb_shown > 0) == (now > 0)) ? s_rb_shown : 0;
    float raw = drag_rubber_raw((float)LV_ABS(prev)) + (float)(LV_ABS(now) - LV_ABS(prev)) * LV_ELASTIC_FACTOR;
    int32_t want = (int32_t)lroundf(drag_rubber(raw));
    if (now < 0) want = -want;
    s_rb_obj = o;
    s_rb_shown = want;
    if (want != now) {
        s_rb_busy = true;
        lv_obj_scroll_by(o, 0, want - now, LV_ANIM_OFF);   // + moves the content down
        s_rb_busy = false;
    }
}

void ui_scroll_rubber(lv_obj_t *list)
{
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_add_event_cb(list, rb_cb, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(list, rb_cb, LV_EVENT_SCROLL_BEGIN, NULL);
    lv_obj_add_event_cb(list, rb_cb, LV_EVENT_DELETE, NULL);
}
