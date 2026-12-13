#include "ui_press.h"
#include "esp_heap_caps.h"

#define PRESS_IN   220   // of 256: 86%
#define PRESS_IN_BIG 246  // of 256: 96%, for anything wider than BIG_W (a card): the same feel, less travel
#define BIG_W      200
#define PRESS_IN_MS  70
#define PRESS_OUT_MS 300
#define THEN_MS    220   // the action waits for the pop

__attribute__((weak)) void ui_haptic_tap(void) {}

// Pictures (app icons) scale; everything else changes its drawn size instead: a
// scaled button tore at its left side mid-bounce (watch.c and music.c, 9-11 Dec).
static void press_exec(void *o, int32_t v)
{
    if (lv_obj_check_type(o, &lv_image_class)) {
        lv_obj_set_style_transform_scale(o, v, 0);
        return;
    }
    int32_t w = lv_obj_get_width(o), h = lv_obj_get_height(o);
    lv_obj_set_style_transform_width(o, w * (v - 256) / 512, 0);
    lv_obj_set_style_transform_height(o, h * (v - 256) / 512, 0);
}
static int32_t press_now(lv_obj_t *o)   // where the squish is now, 256 = full size
{
    if (lv_obj_check_type(o, &lv_image_class)) return lv_obj_get_style_transform_scale_x(o, 0);
    int32_t w = lv_obj_get_width(o);
    return w ? 256 + lv_obj_get_style_transform_width(o, 0) * 512 / w : 256;
}

static void press_anim(lv_obj_t *o, int32_t from, int32_t to, uint32_t ms, lv_anim_path_cb_t path)
{
    lv_anim_delete(o, press_exec);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, press_exec);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, path);
    lv_anim_start(&a);
}

// Never transform_scale on an object with children: LVGL then draws it into a layer as big as
// the card and scales that every frame. On an alert card over the blurred pal that was the
// janky press (13 Dec), and when PSRAM was short the layer couldn't be had and LVGL retried
// it forever: the 20 s freeze and restart after an alert swipe (12 Dec 9:56 PM). Only the
// drawn size changes (press_exec), no layer and no re-layout of the children.
static int32_t press_in_for(lv_obj_t *o) { return lv_obj_get_width(o) > BIG_W ? PRESS_IN_BIG : PRESS_IN; }

static lv_obj_t *s_held;   // the button squished under the finger now

static void press_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    if (lv_event_get_code(e) == LV_EVENT_DELETE) { if (s_held == o) s_held = NULL; return; }
    int32_t now = press_now(o);
    if (now <= 0) now = 256;
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        ui_haptic_tap();
        s_held = o;
        press_anim(o, now, press_in_for(o), PRESS_IN_MS, lv_anim_path_ease_out);
    } else {
        if (s_held == o) s_held = NULL;
        press_anim(o, now, 256, PRESS_OUT_MS, lv_anim_path_overshoot);
    }
}

void ui_press_cancel(void)
{
    lv_obj_t *o = s_held;
    s_held = NULL;
    if (o) press_anim(o, press_now(o) > 0 ? press_now(o) : 256, 256, PRESS_OUT_MS, lv_anim_path_overshoot);
}

void ui_press_squeeze(lv_obj_t *o, bool in)
{
    int32_t now = press_now(o);
    if (now <= 0) now = 256;
    if (in) press_anim(o, now, press_in_for(o), PRESS_IN_MS, lv_anim_path_ease_out);
    else press_anim(o, now, 256, PRESS_OUT_MS, lv_anim_path_overshoot);
}
void ui_press_reset(lv_obj_t *o) { lv_anim_delete(o, press_exec); press_exec(o, 256); }

void ui_press_add(lv_obj_t *o)
{
    lv_obj_set_style_transform_pivot_x(o, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(o, LV_PCT(50), 0);
    lv_obj_add_event_cb(o, press_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(o, press_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(o, press_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(o, press_cb, LV_EVENT_DELETE, NULL);
}

typedef struct { lv_event_cb_t cb; void *ud; lv_obj_t *o; } then_t;

static void then_fire(lv_timer_t *t)
{
    then_t *k = lv_timer_get_user_data(t);
    lv_obj_send_event(k->o, LV_EVENT_READY, NULL);   // the button's own action
}
static void then_click(lv_event_t *e)
{
    then_t *k = lv_event_get_user_data(e);
    lv_timer_t *t = lv_timer_create(then_fire, THEN_MS, k);
    lv_timer_set_repeat_count(t, 1);
}
static void then_free(lv_event_t *e)
{
    then_t *k = lv_event_get_user_data(e);
    lv_anim_delete(k->o, press_exec);
    heap_caps_free(k);
}

void ui_press_add_then(lv_obj_t *o, lv_event_cb_t cb, void *ud)
{
    ui_press_add(o);
    then_t *k = heap_caps_calloc(1, sizeof(*k), MALLOC_CAP_SPIRAM);
    if (!k) { lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, ud); return; }
    *k = (then_t){ cb, ud, o };
    lv_obj_add_event_cb(o, then_click, LV_EVENT_CLICKED, k);
    lv_obj_add_event_cb(o, cb, LV_EVENT_READY, ud);
    lv_obj_add_event_cb(o, then_free, LV_EVENT_DELETE, k);
}
