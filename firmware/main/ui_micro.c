// ui_micro.c: the one-shot micro-animations on screen (see ui_micro.h; timing in micro_anim.c).
// No transforms on groups and no opacity on parents (each would need a layer): sizes, translates
// and each object's own opacity only, so a frame redraws just the small boxes that moved.
#include "ui_micro.h"
#include "micro_anim.h"
#include "haptic.h"
#include "haptic_lab.h"
#include "ui_press.h"
#include "audio.h"
#include "esp_timer.h"
#include "bsp/esp-bsp.h"
#include <stdlib.h>
#include <math.h>

#define ADDED_GREEN 0x30D158   // the system green the status row's bolt uses
#define ADDED_W     8
#define ADDED_H     6

// A prize wheel's ticks (owner, 16 Dec 8:04 PM): the Click buzz and its thump, each gap longer than the
// last, as the wheel slows. The first right away; the speaker has been woken by the touch (audio_click_warm).
#define TICK_GAP_MS   70
#define TICK_SLOW_MS  40   // each gap this much longer
static esp_timer_handle_t s_tick_t;
static int s_ticks_left, s_tick_gap;
static void tick_one(void *arg)
{
    (void)arg;
    int i = hl_preset_find(HL_CLICK);
    if (i < 0 || s_ticks_left <= 0) return;
    hl_seq_t q;
    haptic_lab_seq(i, &q);
    haptic_play_seq(&q, HL_CLICK);   // Click's name: the buzz brings its sound
    if (--s_ticks_left > 0) {
        esp_timer_start_once(s_tick_t, s_tick_gap * 1000);
        s_tick_gap += TICK_SLOW_MS;
    }
}
static int64_t s_tap_at;
void ui_micro_tap(void)
{
    int64_t now = esp_timer_get_time();
    // not in the Haptics app, never over another buzz (a volume drag's Music up ends in a tap too), one per tap
    if (!haptic_tap_ok(hlab_showing(), haptic_busy(), now, s_tap_at)) return;
    s_tap_at = now;
    int i = hl_preset_find(HL_CLICK);
    if (i < 0) return;
    hl_seq_t q;
    haptic_lab_seq(i, &q);
    haptic_play_seq(&q, "tap");
}
// Every control made with ui_press clicks when it's tapped (owner, 16 Dec 8:07/8:09 PM; back 9:03 PM)
void ui_haptic_tap(void) { ui_micro_tap(); }

// Every tap on anything that acts clicks, not only ui_press controls (owner, 16 Dec 10:21 PM: the app
// switcher, settings rows, approving, to-dos): the touch input reports each real tap (never a scroll or
// drag) with the object it landed on. A whole-screen panel (home, a panel's background) only soaks up
// touches, so it stays quiet, as does anything without an event handler or with its own buzz.
static void tap_any_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_param(e);
    if (!o || lv_obj_get_width(o) >= 440 || lv_obj_get_event_count(o) == 0) return;
    if (lv_obj_has_flag(o, UI_PRESS_OWN_HAPTIC)) return;
    ui_micro_tap();
}
void ui_micro_tap_everywhere(void)
{
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER) lv_indev_add_event_cb(in, tap_any_cb, LV_EVENT_CLICKED, NULL);
}

void ui_micro_ticks(int n)
{
    if (!s_tick_t) {
        const esp_timer_create_args_t a = { .callback = tick_one, .name = "ticks" };
        if (esp_timer_create(&a, &s_tick_t) != ESP_OK) return;
    }
    esp_timer_stop(s_tick_t);
    s_ticks_left = n;
    s_tick_gap = TICK_GAP_MS;
    tick_one(NULL);
}

void ui_micro_buzz(const char *preset, bool only_silent)
{
    if (only_silent && !audio_incognito()) return;
    int i = hl_preset_find(preset);
    if (i < 0) return;
    hl_seq_t q;
    haptic_lab_seq(i, &q);
    haptic_play_seq(&q, "micro");   // not the preset's name: Click's speaker tick is for the Haptics app only
}

// ------------------------------------------------------------------ #2 Added!
static lv_obj_t *s_added;            // the whole effect: a clear, unclickable box on the top layer
static lv_obj_t *s_added_circle;
static lv_obj_t *s_confetti[MA_CONFETTI_N];
static int s_added_x, s_added_y, s_added_t;

static void added_tick_draw(lv_event_t *e)
{
    float p = ma_tick(s_added_t);
    if (p <= 0) return;
    lv_obj_t *c = lv_event_get_current_target(e);
    lv_area_t a;
    lv_obj_get_coords(c, &a);
    float d = lv_area_get_width(&a), x0 = a.x1, y0 = a.y1;
    // the tick: down-right, then the long stroke up-right (in parts of the circle)
    const float P[3][2] = { { 0.28f, 0.52f }, { 0.44f, 0.68f }, { 0.73f, 0.36f } };
    float l1 = hypotf(P[1][0] - P[0][0], P[1][1] - P[0][1]), l2 = hypotf(P[2][0] - P[1][0], P[2][1] - P[1][1]);
    float want = p * (l1 + l2);
    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.color = lv_color_white();
    ld.width = (int32_t)(d * 0.09f) < 3 ? 3 : (int32_t)(d * 0.09f);
    ld.round_start = ld.round_end = 1;
    ld.opa = (lv_opa_t)(255 * ma_added_opa(s_added_t));
    for (int s = 0; s < 2 && want > 0; s++) {
        float len = s ? l2 : l1, k = want >= len ? 1 : want / len;
        ld.p1.x = (lv_value_precise_t)(x0 + d * P[s][0]);
        ld.p1.y = (lv_value_precise_t)(y0 + d * P[s][1]);
        ld.p2.x = (lv_value_precise_t)(x0 + d * (P[s][0] + k * (P[s + 1][0] - P[s][0])));
        ld.p2.y = (lv_value_precise_t)(y0 + d * (P[s][1] + k * (P[s + 1][1] - P[s][1])));
        lv_draw_line(lv_event_get_layer(e), &ld);
        want -= len;
    }
}

static void added_exec(void *var, int32_t t)
{
    (void)var;
    s_added_t = t;
    int d = (int)lroundf(MA_ADDED_D * ma_added_scale(t));
    if (d < 1) d = 1;
    if (lv_obj_get_width(s_added_circle) != d) {
        lv_obj_set_size(s_added_circle, d, d);
        lv_obj_set_pos(s_added_circle, s_added_x - d / 2, s_added_y - d / 2);
    }
    lv_opa_t opa = (lv_opa_t)(255 * ma_added_opa(t));
    if (lv_obj_get_style_bg_opa(s_added_circle, 0) != opa) lv_obj_set_style_bg_opa(s_added_circle, opa, 0);
    if (t >= MA_TICK_T0 && t <= MA_TICK_T0 + MA_TICK_MS + 40) lv_obj_invalidate(s_added_circle);   // the tick drawing in
    for (int i = 0; i < MA_CONFETTI_N; i++) {
        float dx, dy, o;
        ma_confetti(i, t, &dx, &dy, &o);
        lv_obj_t *c = s_confetti[i];
        if (o <= 0) {
            if (!lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(c, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(c, s_added_x + (int)lroundf(dx) - ADDED_W / 2, s_added_y + (int)lroundf(dy) - ADDED_H / 2);
        lv_obj_set_style_bg_opa(c, (lv_opa_t)(255 * o), 0);
    }
}

static void added_done(lv_anim_t *a)
{
    (void)a;
    if (s_added) lv_obj_delete(s_added);   // the delete event clears the pointers
}

static void added_deleted(lv_event_t *e)
{
    (void)e;
    s_added = NULL;
    s_added_circle = NULL;
}

static lv_obj_t *plain(lv_obj_t *parent, int w, int h, int radius, uint32_t rgb)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(rgb), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

void ui_micro_added(int x, int y)
{
    static const uint32_t colours[MA_CONFETTI_N] = { 0xFF453A, 0xFFD60A, 0x0A84FF, 0x30D158, 0xBF5AF2, 0xFF9F0A, 0x64D2FF, 0xFF375F };
    if (bsp_display_lock(2000) != ESP_OK) return;   // called from the main loop: never an endless wait
    if (s_added) lv_obj_delete(s_added);   // a second one starts over
    s_added_x = x;
    s_added_y = y;
    s_added = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_added);
    lv_obj_remove_flag(s_added, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_added, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_added, 466, 466);
    lv_obj_add_event_cb(s_added, added_deleted, LV_EVENT_DELETE, NULL);
    for (int i = 0; i < MA_CONFETTI_N; i++) {   // behind the circle: they burst from its edge
        s_confetti[i] = plain(s_added, ADDED_W, ADDED_H, 2, colours[i]);
        lv_obj_add_flag(s_confetti[i], LV_OBJ_FLAG_HIDDEN);
    }
    s_added_circle = plain(s_added, 1, 1, LV_RADIUS_CIRCLE, ADDED_GREEN);
    lv_obj_add_event_cb(s_added_circle, added_tick_draw, LV_EVENT_DRAW_MAIN_END, NULL);
    s_added_t = 0;
    added_exec(NULL, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_added);
    lv_anim_set_exec_cb(&a, added_exec);
    lv_anim_set_values(&a, 0, MA_ADDED_TOTAL_MS);
    lv_anim_set_duration(&a, MA_ADDED_TOTAL_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, added_done);
    lv_anim_start(&a);
    bsp_display_unlock();
    ui_micro_buzz("Success", true);
}

// ------------------------------------------------------------------ #3 Nope shake
static void shake_exec(void *o, int32_t t) { lv_obj_set_style_translate_x(o, (int32_t)lroundf(ma_shake_x(t)), 0); }
static void shake_done(lv_anim_t *a) { lv_obj_remove_local_style_prop(a->var, LV_STYLE_TRANSLATE_X, 0); }

void ui_micro_shake(lv_obj_t *o, bool haptic)
{
    if (haptic) ui_micro_buzz("Error", true);
    if (!o) return;
    lv_anim_delete(o, shake_exec);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, shake_exec);
    lv_anim_set_values(&a, 0, MA_SHAKE_MS);
    lv_anim_set_duration(&a, MA_SHAKE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, shake_done);
    lv_anim_start(&a);
}

// ------------------------------------------------------------------ #4 Bolt pop
static void bolt_exec(void *o, int32_t t)
{
    float s = ma_bolt_scale(t);
    if (s < 0.02f) s = 0.02f;
    lv_obj_set_style_transform_scale(o, (int32_t)lroundf(256 * s), 0);
}
static void bolt_done(lv_anim_t *a)
{
    // no transform at rest: back to a plain label (a scale of 256 would still need a layer)
    lv_obj_remove_local_style_prop(a->var, LV_STYLE_TRANSFORM_SCALE_X, 0);
    lv_obj_remove_local_style_prop(a->var, LV_STYLE_TRANSFORM_SCALE_Y, 0);
}

typedef struct { int cx, cy, h; } ring_t;
static void ring_exec(void *o, int32_t t)
{
    ring_t *r = lv_obj_get_user_data(o);
    float opa;
    int d = (int)lroundf(r->h * ma_ring(t, &opa));
    lv_obj_set_size(o, d, d);
    lv_obj_set_pos(o, r->cx - d / 2, r->cy - d / 2);
    lv_obj_set_style_border_opa(o, (lv_opa_t)(255 * opa), 0);
}
static void ring_done(lv_anim_t *a)
{
    lv_obj_t *o = a->var;
    free(lv_obj_get_user_data(o));
    lv_obj_delete(o);
}

void ui_micro_bolt_pop(lv_obj_t *bolt, uint32_t rgb)
{
    if (!bolt || lv_obj_has_flag(bolt, LV_OBJ_FLAG_HIDDEN)) return;
    lv_obj_t *parent = lv_obj_get_parent(bolt);
    if (parent) lv_obj_add_flag(parent, LV_OBJ_FLAG_OVERFLOW_VISIBLE);   // the 1.3x overshoot isn't cut off
    lv_obj_set_style_transform_pivot_x(bolt, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(bolt, lv_pct(50), 0);
    lv_anim_delete(bolt, bolt_exec);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, bolt);
    lv_anim_set_exec_cb(&a, bolt_exec);
    lv_anim_set_values(&a, 0, MA_BOLT_MS);
    lv_anim_set_duration(&a, MA_BOLT_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, bolt_done);
    bolt_exec(bolt, 0);
    lv_anim_start(&a);

    // the ring, only where it would be seen (the drawer's bolt pops unseen while home shows)
    if (lv_obj_get_screen(bolt) != lv_screen_active() || !lv_obj_is_visible(bolt)) return;
    ring_t *r = malloc(sizeof(*r));
    if (!r) return;
    lv_obj_update_layout(bolt);
    lv_area_t c;
    lv_obj_get_coords(bolt, &c);
    r->cx = (c.x1 + c.x2) / 2;
    r->cy = (c.y1 + c.y2) / 2;
    r->h = lv_area_get_height(&c);
    lv_obj_t *o = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(rgb), 0);
    lv_obj_set_user_data(o, r);
    ring_exec(o, 0);
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, ring_exec);
    lv_anim_set_values(&a, 0, MA_RING_MS);
    lv_anim_set_duration(&a, MA_RING_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, ring_done);
    lv_anim_start(&a);
}

// ------------------------------------------------------------------ #5 Squishy toggle
typedef struct { int t; bool on; } squish_t;   // t < 0: at rest

static void squish_exec(void *sw, int32_t t)
{
    squish_t *s = lv_obj_get_user_data(sw);
    s->t = t;
    lv_obj_invalidate(sw);
}
static void squish_done(lv_anim_t *a)
{
    squish_t *s = lv_obj_get_user_data(a->var);
    s->t = -1;
    lv_obj_invalidate(a->var);
}

static void squish_event(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_current_target(e);
    squish_t *s = lv_obj_get_user_data(sw);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_DELETE) {
        free(s);
        lv_obj_set_user_data(sw, NULL);
        return;
    }
    if (!s) return;
    if (code == LV_EVENT_REFR_EXT_DRAW_SIZE) {   // room for the overshoot past the track's end
        lv_event_set_ext_draw_size(e, (int32_t)MA_SQUISH_OVER_PX + 3);
        return;
    }
    if (code == LV_EVENT_VALUE_CHANGED) {
        s->on = lv_obj_has_state(sw, LV_STATE_CHECKED);
        lv_anim_delete(sw, squish_exec);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, sw);
        lv_anim_set_exec_cb(&a, squish_exec);
        lv_anim_set_values(&a, 0, MA_SQUISH_MS);
        lv_anim_set_duration(&a, MA_SQUISH_MS);
        lv_anim_set_path_cb(&a, lv_anim_path_linear);
        lv_anim_set_completed_cb(&a, squish_done);
        squish_exec(sw, 0);
        lv_anim_start(&a);
        ui_micro_buzz(HL_CLICK, false);   // a touch: always, like the Silent pill
        return;
    }
    if (code != LV_EVENT_DRAW_MAIN_END) return;
    // the knob, as lv_switch places it (a circle the track's height, its paddings applied), at
    // our own position along the travel, stretched about its centre
    lv_area_t c;
    lv_obj_get_coords(sw, &c);
    int32_t h = lv_area_get_height(&c), travel = lv_area_get_width(&c) - h;
    float pos;
    if (s->t < 0) pos = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    else {
        float p = ma_squish_pos(s->t, (float)travel);
        pos = s->on ? p : 1 - p;
    }
    int32_t pl = lv_obj_get_style_pad_left(sw, LV_PART_KNOB), pr = lv_obj_get_style_pad_right(sw, LV_PART_KNOB);
    int32_t pt = lv_obj_get_style_pad_top(sw, LV_PART_KNOB), pb = lv_obj_get_style_pad_bottom(sw, LV_PART_KNOB);
    // lv_switch: x1 = left + travel * pos, the knob [x1 - pl, x1 + h - 1 + pr] (pad -3: 26 px in 32)
    float kw = (float)(h + pl + pr), cx = c.x1 + travel * pos + (h + pr - pl) / 2.0f;
    float w = kw * (s->t < 0 ? 1 : ma_squish_w(s->t));
    lv_area_t k = {
        .x1 = (int32_t)lroundf(cx - w / 2), .x2 = (int32_t)lroundf(cx + w / 2) - 1,
        .y1 = c.y1 - pt, .y2 = c.y2 + pb,
    };
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = lv_obj_get_style_bg_color(sw, LV_PART_KNOB);
    d.bg_opa = LV_OPA_COVER;
    lv_draw_rect(lv_event_get_layer(e), &d, &k);
}

void ui_micro_squish_switch(lv_obj_t *sw)
{
    squish_t *s = calloc(1, sizeof(*s));
    if (!s) return;   // no memory: the switch keeps LVGL's own knob
    s->t = -1;
    lv_obj_set_user_data(sw, s);
    lv_obj_set_style_anim_duration(sw, 0, 0);                    // LVGL's knob jumps (and is clear)
    lv_obj_set_style_bg_opa(sw, LV_OPA_TRANSP, LV_PART_KNOB);    // its colour still comes from the style
    lv_obj_set_style_bg_opa(sw, LV_OPA_TRANSP, LV_PART_KNOB | LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, squish_event, LV_EVENT_ALL, NULL);
    lv_obj_refresh_ext_draw_size(sw);
}
