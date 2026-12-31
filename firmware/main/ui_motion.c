// ui_motion.c: see ui_motion.h
#include "ui_motion.h"
#include <math.h>
#include <stdlib.h>
#include "ui_frost.h"
#include "ui_meas.h"
#include "src/core/lv_obj_scroll_private.h"   // lv_obj_scroll_by_raw

#define T_ONE 1024   // the animation counts 0..T_ONE evenly; the curve is ours

static void run(void *var, lv_anim_exec_xcb_t exec, int ms, lv_anim_completed_cb_t done)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, var);
    lv_anim_set_exec_cb(&a, exec);
    lv_anim_set_values(&a, 0, T_ONE);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}

// ------------------------------------------------------------------ the end of a list
static struct {
    lv_obj_t *list;
    void (*done)(void);
    lv_obj_t *mark;      // the last row as last drawn, and where in the list (shift included)
    int32_t mark_y;
    int32_t off;         // px the rows are shifted now
    lv_obj_t *solo;      // only this row is shifted (NULL: the whole list); it may be deleted meanwhile, so by address only
    float from, v, t;    // this glide; v as in ui_motion_left
    int ms;
    float carry;         // px per ms it had when lifted
    uint32_t lift_ms, log_ms;
    bool logging, logged;
} s_g;

static int32_t row_y(lv_obj_t *list, lv_obj_t *row)
{
    lv_area_t l, r;
    lv_obj_get_coords(list, &l);
    lv_obj_get_coords(row, &r);
    return r.y1 - l.y1;
}

static void seen_cb(lv_event_t *e)
{
    lv_obj_t *l = lv_event_get_current_target(e);
    uint32_t n = lv_obj_get_child_count(l);
    if (l != s_g.list || !n) return;
    s_g.mark = lv_obj_get_child(l, n - 1);
    s_g.mark_y = row_y(l, s_g.mark);
}
void ui_glide_watch(lv_obj_t *list, void (*done)(void))
{
    s_g.list = list;
    s_g.done = done;
    s_g.mark = NULL;
    lv_obj_add_event_cb(list, seen_cb, LV_EVENT_DRAW_MAIN, NULL);
}
int32_t ui_glide_off(lv_obj_t *list) { return list == s_g.list ? s_g.off : 0; }

static lv_obj_t *still_there(lv_obj_t *row)
{
    for (uint32_t n = lv_obj_get_child_count(s_g.list); n; n--)
        if (lv_obj_get_child(s_g.list, n - 1) == row) return row;
    return NULL;
}
static void shift_to(int32_t off)
{
    if (off == s_g.off) return;
    int32_t d = off - s_g.off;
    s_g.off = off;
    if (s_g.solo) {
        if (still_there(s_g.solo)) lv_obj_set_style_translate_y(s_g.solo, off, 0);
        ui_frost_motion();   // the glass keeps its blur, as in a whole list's glide (nav.c, its LV_EVENT_SCROLL; none here)
        return;
    }
    // as LVGL's own animated scroll moves a list: one begin and one end for the whole glide (glide_ends), not a pair
    // every frame. Each end used to repaint the whole screen and write the chat's scroll lines to the serial port in
    // the LVGL task (22 Dec, "messages glide" 24.8 fps)
    lv_obj_scroll_by_raw(s_g.list, 0, d);
}
static void glide_ends(void)   // the whole list was moving: its one scroll end
{
    if (!s_g.solo && s_g.list) lv_obj_send_event(s_g.list, LV_EVENT_SCROLL_END, NULL);
}
static void glide_exec(void *o, int32_t v)
{
    (void)o;
    s_g.t = v / (float)T_ONE;
    float left = ui_motion_left(s_g.t, s_g.from, s_g.v);
    shift_to((int32_t)(left < 0 ? left - 0.5f : left + 0.5f));
}
static void glide_done(lv_anim_t *a)
{
    (void)a;
    shift_to(0);
    glide_ends();
    if (s_g.logging) ui_meas_end("messages glide");
    s_g.logging = false;
    if (s_g.done) s_g.done();
}
void ui_glide_lift(lv_obj_t *list)
{
    if (list != s_g.list || !lv_anim_delete(&s_g, glide_exec)) return;
    const float h = 0.01f;   // its speed now
    s_g.carry = (ui_motion_left(s_g.t + h, s_g.from, s_g.v) - ui_motion_left(s_g.t, s_g.from, s_g.v)) / (h * s_g.ms);
    s_g.lift_ms = lv_tick_get();
    shift_to(0);
    glide_ends();
}
void ui_glide_forget(lv_obj_t *list)
{
    ui_glide_lift(list);
    if (list == s_g.list) { s_g.mark = NULL; s_g.carry = 0; }
}
static void go(lv_obj_t *list, int ms, int32_t most)   // most: 0 the whole list
{
    if (list != s_g.list || !s_g.mark || s_g.off) return;
    float carry = lv_tick_elaps(s_g.lift_ms) < 20 ? s_g.carry : 0;
    s_g.carry = 0;
    lv_obj_update_layout(list);
    lv_obj_t *row = still_there(s_g.mark);   // it may have gone since (the typing dots)
    if (!row) return;
    int32_t d = s_g.mark_y - row_y(list, row);
    if (abs(d) < 3 || abs(d) > lv_obj_get_height(list)) return;   // nothing to see, or a different place altogether
    s_g.solo = most ? lv_obj_get_child(list, lv_obj_get_child_count(list) - 1) : NULL;
    if (most) d = d > most ? most : d < -most ? -most : d;
    s_g.from = d;
    s_g.v = carry * ms;
    s_g.ms = ms;
    s_g.t = 0;
    if (!s_g.solo) lv_obj_send_event(list, LV_EVENT_SCROLL_BEGIN, NULL);   // (no animation in it: the rubber band leaves it be)
    shift_to(d);
    if (!s_g.logging && (!s_g.logged || lv_tick_elaps(s_g.log_ms) > 20000)) {   // one line in 20 s: a long answer is many small ones
        s_g.log_ms = lv_tick_get();
        s_g.logged = true;
        s_g.logging = true;
        ui_meas_begin("messages glide");
    }
    run(&s_g, glide_exec, ms, glide_done);
}
void ui_glide_go(lv_obj_t *list, int ms) { go(list, ms, 0); }
void ui_glide_go_newest(lv_obj_t *list, int ms, int32_t most) { go(list, ms, most); }

// ------------------------------------------------------------------ rows closing up
#define ROWS_MAX 32
static struct { lv_obj_t *o; int32_t y, from; } s_r[ROWS_MAX];
static int s_rn;
static const char *s_rname;
static void (*s_rdone)(lv_obj_t *gone);
static lv_obj_t *s_rgone;   // compared only: its list may have been refilled, the row deleted
static void rows_exec(void *gone, int32_t v);

void ui_rows_mark(lv_obj_t *list)
{
    s_rn = 0;
    lv_obj_update_layout(list);
    for (uint32_t i = 0; i < lv_obj_get_child_count(list) && s_rn < ROWS_MAX; i++) {
        lv_obj_t *c = lv_obj_get_child(list, i);
        s_r[s_rn].o = c;
        s_r[s_rn++].y = row_y(list, c);
    }
    // another row went while they were still sliding: that move ends here, and the next starts from where they are
    if (s_rgone && lv_anim_delete(s_rgone, rows_exec)) {
        for (int k = 0; k < s_rn; k++)
            if (lv_obj_get_style_translate_y(s_r[k].o, 0)) lv_obj_set_style_translate_y(s_r[k].o, 0, 0);
        if (s_rdone) s_rdone(s_rgone);
    }
    s_rgone = NULL;
}
static void rows_exec(void *gone, int32_t v)
{
    lv_obj_t *list = lv_obj_get_parent(gone);
    float left = 1 - ui_motion_ease(v / (float)T_ONE);
    for (uint32_t i = 0; i < lv_obj_get_child_count(list); i++) {
        lv_obj_t *c = lv_obj_get_child(list, i);
        for (int k = 0; k < s_rn; k++) {
            if (s_r[k].o != c || !s_r[k].from) continue;
            int32_t y = (int32_t)lroundf(s_r[k].from * left);
            if (lv_obj_get_style_translate_y(c, 0) != y) lv_obj_set_style_translate_y(c, y, 0);
        }
    }
}
static void rows_done(lv_anim_t *a)
{
    ui_meas_end(s_rname);
    s_rn = 0;
    s_rgone = NULL;
    if (s_rdone) s_rdone(a->var);
}
void ui_rows_go(lv_obj_t *list, lv_obj_t *gone, int ms, const char *name, void (*done)(lv_obj_t *gone))
{
    lv_obj_update_layout(list);
    for (int k = 0; k < s_rn; k++) {   // (the same rows: nothing was deleted since the mark)
        s_r[k].from = s_r[k].o == gone ? 0 : s_r[k].y - row_y(list, s_r[k].o);
    }
    s_rname = name;
    s_rgone = gone;
    s_rdone = done;
    ui_meas_begin(name);
    rows_exec(gone, 0);
    run(gone, rows_exec, ms, rows_done);
}
