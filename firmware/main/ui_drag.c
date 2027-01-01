#include "ui_drag.h"
#include "lvgl.h"
#include "drag_logic.h"
#include "ui_press.h"
#include "esp_log.h"
#include "gesture_physics.h"
#include <math.h>

bool ui_finger_down(void)
{
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED) return true;
    return false;
}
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

// A page that fits on the screen has nothing to scroll, and LVGL then gives it no elastic either:
// it sat dead under the finger (17 Dec).
// Then the page itself follows an up-or-down drag on the same rubber band (drag_rubber,
// half speed and stiffening) and springs back on letting go (drag_rubber_back). The first 10 px
// decide, as for sliders: a sideways drag is left to the swipes. One finger, one page at a time.
static lv_obj_t *s_st_obj;
static lv_point_t s_st_p0;
static int s_st_mode;   // 0 undecided, 1 the page follows, 2 swiping back, -1 not ours

// ---- swipe back, iOS-style (17 Dec): sideways to the right on a page that has
// one to go back to, the page moves with the finger and the one under it follows from -30 %; let go
// past 35 % of the width (or flicked there) and it goes back, else it springs home. The finger is
// followed from a timer once it's ours (LVGL's own press is reset, so no row under it is clicked and
// no gesture fires on release).
#define BK_W    466
#define BK_PEEK 140   // 30 %
static const ui_back_t *s_bk;
static lv_obj_t *s_bk_page, *s_bk_under;
static lv_timer_t *s_bk_timer;
static lv_indev_t *s_bk_in;   // the pointer that started it (a perf run's stroke is its own)
static ui_drag_t s_bk_g;
static int32_t s_bk_x0;
static lv_opa_t s_bk_opa0;
static void bk_apply(void *key, int32_t x)
{
    (void)key;
    if (x < 0) x = 0;
    if (s_bk_page) lv_obj_set_style_translate_x(s_bk_page, x, 0);
    int32_t ux = -BK_PEEK + x * BK_PEEK / BK_W;
    if (s_bk_under) lv_obj_set_style_translate_x(s_bk_under, ux, 0);
    if (s_bk_under && s_bk && s_bk->clear) lv_obj_set_width(s_bk_under, x - ux > 0 ? x - ux : 0);   // shown only left of the page
}
static void bk_reset(void)
{
    if (s_bk_page) {
        lv_obj_set_style_translate_x(s_bk_page, 0, 0);
        lv_obj_set_style_bg_opa(s_bk_page, s_bk_opa0, 0);
    }
    if (s_bk_under) lv_obj_set_style_translate_x(s_bk_under, 0, 0);
    if (s_bk_under && s_bk && s_bk->clear) lv_obj_set_width(s_bk_under, BK_W);
    s_bk_page = s_bk_under = NULL;
}
static void bk_gone(void *key) { (void)key; const ui_back_t *b = s_bk; bk_reset(); if (b) b->commit(); }
static void bk_home(void *key) { (void)key; const ui_back_t *b = s_bk; bk_reset(); if (b) b->cancel(); }
static void bk_tick(lv_timer_t *t)
{
    lv_indev_t *in = s_bk_in;
    lv_point_t p = { 0 };
    if (in) lv_indev_get_point(in, &p);
    float x = (float)(p.x - s_bk_x0);
    if (in && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED) {
        ui_drag_move(&s_bk_g, p.x);
        bk_apply(&s_bk, (int32_t)(x < 0 ? 0 : x));
        return;
    }
    lv_timer_delete(t);
    s_bk_timer = NULL;
    float v = ui_drag_velocity(&s_bk_g);
    bool back = ui_drag_project(x, v) > BK_W * 35 / 100;
    ESP_LOGI("ui_drag", "swipe back: let go at %d px, %d px/s: %s", (int)x, (int)(v * 1000), back ? "back" : "stays");
    gp_spring(&s_bk, bk_apply, back ? bk_gone : bk_home, x < 0 ? 0 : x, back ? BK_W : 0, v, 0.38f, back ? 1.0f : 0.85f);
}
static bool bk_start(lv_obj_t *page, const ui_back_t *b, lv_point_t p)
{
    if (!b || !b->can() || s_bk_timer || gp_spring_running(&s_bk)) return false;
    s_bk = b;
    s_bk_page = page;
    s_bk_under = b->under();   // shown, at rest, behind the page
    s_bk_opa0 = lv_obj_get_style_bg_opa(page, 0);
    if (!b->clear) {
        lv_obj_set_style_bg_color(page, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);   // the page covers what's under it while it moves
    }
    s_bk_x0 = s_st_p0.x;
    ui_drag_begin(&s_bk_g, s_st_p0.x);
    ui_drag_move(&s_bk_g, p.x);
    bk_apply(&s_bk, p.x - s_bk_x0);
    lv_indev_t *in = lv_indev_active();
    s_bk_in = in;
    ui_press_cancel();               // the row under the finger lets go of its squish
    if (in) { lv_indev_reset(in, NULL); lv_indev_wait_release(in); }   // no click, no gesture
    s_bk_timer = lv_timer_create(bk_tick, 10, NULL);
    return true;
}
static void st_exec(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static bool st_fits(lv_obj_t *o) { return lv_obj_get_scroll_top(o) <= 0 && lv_obj_get_scroll_bottom(o) <= 0; }
static void st_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_DELETE) { if (s_st_obj == o) s_st_obj = NULL; return; }
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (code == LV_EVENT_PRESSED) {
        s_st_obj = o;
        s_st_p0 = p;
        s_st_mode = 0;
        return;
    }
    if (o != s_st_obj) return;
    if (code == LV_EVENT_PRESSING) {
        if (s_st_mode < 0) return;
        int dx = p.x - s_st_p0.x, dy = p.y - s_st_p0.y;
        if (s_st_mode == 0) {
            int d = drag_slide_decide(dx, dy);
            if (d == 0) return;
            if (d > 0 && dx > 0) {   // to the right: back, if the page has somewhere to go back to
                s_st_mode = -1;
                bk_start(o, lv_event_get_user_data(e), p);
                return;
            }
            const ui_back_t *b = lv_event_get_user_data(e);
            s_st_mode = d < 0 && st_fits(o) && !(b && b->no_stretch) ? 1 : -1;   // up or down, on a page that can't scroll
            if (s_st_mode < 0) return;
            lv_anim_delete(o, st_exec);
        }
        int32_t shown = (int32_t)lroundf(drag_rubber((float)LV_ABS(dy)));
        lv_obj_set_style_translate_y(o, dy < 0 ? -shown : shown, 0);
        return;
    }
    if (s_st_mode == 1) {   // let go (or lost): back to rest
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, o);
        lv_anim_set_exec_cb(&a, st_exec);
        lv_anim_set_values(&a, lv_obj_get_style_translate_y(o, 0), 0);
        lv_anim_set_duration(&a, DRAG_RUBBER_BACK_MS);
        lv_anim_set_path_cb(&a, rb_back_path);
        lv_anim_start(&a);
    }
    s_st_mode = 0;
}

// The title's own opacity (no layer: LVGL hands it down to the label). Asked for by place, so it is right after a scroll, a page put in
// the list's place or a new layout alike
#define SHEET_TITLE LV_OBJ_FLAG_USER_2
#define TITLE_HALF  11   // the middle of its line to the top of its capitals
#define TITLE_FADE  14   // px over which it goes; at rest it is clear of that
void ui_sheet_title(lv_obj_t *o) { lv_obj_add_flag(o, SHEET_TITLE); }
static lv_obj_t *title_in(lv_obj_t *o, int deep)
{
    for (int i = 0, seen = 0; i < (int)lv_obj_get_child_count(o) && seen < 3; i++) {
        lv_obj_t *c = lv_obj_get_child(o, i);
        if (lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) continue;
        seen++;
        if (lv_obj_has_flag(c, SHEET_TITLE)) return c;
        lv_obj_t *t = deep ? title_in(c, deep - 1) : NULL;
        if (t) return t;
    }
    return NULL;
}
static void title_cb(lv_event_t *e)
{
    lv_obj_t *t = title_in(lv_event_get_current_target(e), 1);
    if (!t) return;
    lv_area_t a;
    lv_obj_get_coords(t, &a);
    const int over = (a.y1 + a.y2) / 2 - TITLE_HALF - (UI_SHEET_GRAB_Y + UI_SHEET_GRAB_H + 2);
    const lv_opa_t v = over <= 0 ? LV_OPA_TRANSP : over >= TITLE_FADE ? LV_OPA_COVER : over * LV_OPA_COVER / TITLE_FADE;
    if (lv_obj_get_style_opa(t, 0) != v) lv_obj_set_style_opa(t, v, 0);
}

void ui_scroll_rubber(lv_obj_t *list)
{
    lv_obj_add_event_cb(list, title_cb, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(list, title_cb, LV_EVENT_LAYOUT_CHANGED, NULL);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_add_event_cb(list, rb_cb, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(list, rb_cb, LV_EVENT_SCROLL_BEGIN, NULL);
    lv_obj_add_event_cb(list, rb_cb, LV_EVENT_DELETE, NULL);
}

// The pages that follow the finger, so a control on one that doesn't bubble its events (the back
// button) can still hand a drag that starts on it to its page (ui_page_follow_hand_up)
#define FOLLOW_MAX 8
static lv_obj_t *s_follow[FOLLOW_MAX];
static void follow_gone(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    for (int i = 0; i < FOLLOW_MAX; i++) if (s_follow[i] == o) s_follow[i] = NULL;
}
static bool is_follow(lv_obj_t *o)
{
    for (int i = 0; i < FOLLOW_MAX; i++) if (o && s_follow[i] == o) return true;
    return false;
}
static void hand_up_cb(lv_event_t *e)
{
    lv_obj_t *p = lv_obj_get_parent(lv_event_get_current_target(e));
    while (p && !is_follow(p)) p = lv_obj_get_parent(p);
    if (p) lv_obj_send_event(p, lv_event_get_code(e), NULL);
}
void ui_page_follow_hand_up(lv_obj_t *o)
{
    lv_obj_add_event_cb(o, hand_up_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(o, hand_up_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(o, hand_up_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(o, hand_up_cb, LV_EVENT_PRESS_LOST, NULL);
}

void ui_page_follow_back(lv_obj_t *page, const ui_back_t *back)
{
    for (int i = 0; i < FOLLOW_MAX; i++) if (!s_follow[i]) { s_follow[i] = page; break; }
    lv_obj_add_event_cb(page, follow_gone, LV_EVENT_DELETE, NULL);
    ui_scroll_rubber(page);   // past either end of a page that scrolls
    lv_obj_add_event_cb(page, st_cb, LV_EVENT_PRESSED, (void *)back);
    lv_obj_add_event_cb(page, st_cb, LV_EVENT_PRESSING, (void *)back);
    lv_obj_add_event_cb(page, st_cb, LV_EVENT_RELEASED, (void *)back);
    lv_obj_add_event_cb(page, st_cb, LV_EVENT_PRESS_LOST, (void *)back);
    lv_obj_add_event_cb(page, st_cb, LV_EVENT_DELETE, (void *)back);
}
void ui_page_follow(lv_obj_t *page) { ui_page_follow_back(page, NULL); }

lv_obj_t *ui_close_strip(lv_obj_t *panel)
{
    lv_obj_t *s = lv_obj_create(panel);
    lv_obj_remove_style_all(s);   // transparent: the list shows through
    lv_obj_set_size(s, 466, 466 - UI_CLOSE_STRIP_Y);
    lv_obj_set_pos(s, 0, UI_CLOSE_STRIP_Y);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    return s;
}

// see ui_drag.h. The bar is the child marked LV_OBJ_FLAG_USER_4 (a cleaned list loses it; it's made again)
void ui_sheet_grabber(lv_obj_t *sheet, int y)
{
    if (!sheet) return;
    bool show = y >= 0;
    lv_obj_t *g = NULL;
    uint32_t n = lv_obj_get_child_count(sheet);
    for (uint32_t i = 0; i < n && !g; i++) {
        lv_obj_t *c = lv_obj_get_child(sheet, n - 1 - i);   // usually the last
        if (lv_obj_has_flag(c, LV_OBJ_FLAG_USER_4)) g = c;
    }
    if (!g) {
        if (!show) return;
        g = lv_obj_create(sheet);
        lv_obj_remove_style_all(g);
        lv_obj_set_size(g, UI_SHEET_GRAB_W, UI_SHEET_GRAB_H);
        lv_obj_set_style_radius(g, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(g, lv_color_hex(UI_SHEET_GRAB_RGB), 0);
        lv_obj_set_style_bg_opa(g, LV_OPA_COVER, 0);
        lv_obj_remove_flag(g, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(g, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_USER_4);
    }
    if (show) {
        lv_obj_set_pos(g, (466 - UI_SHEET_GRAB_W) / 2, y);
        lv_obj_remove_flag(g, LV_OBJ_FLAG_HIDDEN);
    }
    else lv_obj_add_flag(g, LV_OBJ_FLAG_HIDDEN);
    if (show && lv_obj_get_index(g) != (int32_t)lv_obj_get_child_count(sheet) - 1) lv_obj_move_foreground(g);
}
