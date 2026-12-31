#include "ui_press.h"
#include "ui_drag.h"
#include "sdkconfig.h"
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
// it forever: the 20 s freeze and restart after an alert swipe (12 Dec). Only the
// drawn size changes (press_exec), no layer and no re-layout of the children.
static int32_t press_in_for(lv_obj_t *o) { return lv_obj_get_width(o) > BIG_W ? PRESS_IN_BIG : PRESS_IN; }

static lv_obj_t *s_held;   // the button squished under the finger now

#define HALO_OPA   51    // white at 20%
#define HALO_NUM   5     // diameter = button * 5/4
#define HALO_FROM  180   // of 256: grows from 70% with the squish in
static lv_obj_t *s_halo;      // the one halo; NULL until first used or after its parent went
static lv_obj_t *s_halo_for;  // the button it is behind now
static void halo_exec(void *h, int32_t v)   // v: 0 gone .. 256 full
{
    int32_t d = lv_obj_get_width(h);
    int32_t sc = HALO_FROM + (256 - HALO_FROM) * v / 256;
    lv_obj_set_style_transform_width(h, d * (sc - 256) / 512, 0);
    lv_obj_set_style_transform_height(h, d * (sc - 256) / 512, 0);
    lv_obj_set_style_bg_opa(h, (lv_opa_t)(HALO_OPA * (v < 0 ? 0 : v > 256 ? 256 : v) / 256), 0);
}
static void halo_gone(lv_event_t *e) { (void)e; s_halo = NULL; s_halo_for = NULL; }
static void halo_anim(int32_t to, uint32_t ms, lv_anim_path_cb_t path)
{
    if (!s_halo) return;
    int32_t now = HALO_OPA ? lv_obj_get_style_bg_opa(s_halo, 0) * 256 / HALO_OPA : 0;
    lv_anim_delete(s_halo, halo_exec);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_halo);
    lv_anim_set_exec_cb(&a, halo_exec);
    lv_anim_set_values(&a, now, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, path);
    lv_anim_start(&a);
}
static void halo_show(lv_obj_t *o)
{
    lv_obj_t *par = lv_obj_get_parent(o);
    if (!par) return;
    if (s_halo && lv_obj_get_parent(s_halo) != par) { lv_obj_delete(s_halo); s_halo = NULL; }
    if (!s_halo) {
        s_halo = lv_obj_create(par);
        lv_obj_remove_style_all(s_halo);
        lv_obj_set_style_radius(s_halo, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(s_halo, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(s_halo, 0, 0);
        lv_obj_remove_flag(s_halo, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(s_halo, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_add_event_cb(s_halo, halo_gone, LV_EVENT_DELETE, NULL);
    }
    lv_obj_update_layout(o);
    int32_t w = lv_obj_get_width(o), h = lv_obj_get_height(o);
    int32_t d = (w > h ? w : h) * HALO_NUM / 4, hw = d, hh = d;
    if (w * 4 > h * 5) { hw = w + 8; hh = h; }   // a wide button (the "< Title" back): a pill around it, not a huge circle
    lv_obj_set_size(s_halo, hw, hh);
    lv_obj_set_pos(s_halo, lv_obj_get_x(o) + w / 2 - hw / 2, lv_obj_get_y(o) + h / 2 - hh / 2);
    lv_obj_move_to_index(s_halo, lv_obj_get_index(o));   // right behind the button
    s_halo_for = o;
    halo_anim(256, PRESS_IN_MS, lv_anim_path_ease_out);
}
static void halo_hide(lv_obj_t *o)
{
    if (s_halo && s_halo_for == o) halo_anim(0, PRESS_OUT_MS, lv_anim_path_ease_out);
}
static void halo_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) halo_show(o);
    else if (c == LV_EVENT_DELETE) { if (s_halo_for == o) s_halo_for = NULL; }
    else halo_hide(o);
}

static void press_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    if (lv_event_get_code(e) == LV_EVENT_DELETE) { if (s_held == o) s_held = NULL; return; }
    int32_t now = press_now(o);
    if (now <= 0) now = 256;
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {   // a real tap, not a scroll or drag
        // on again (16 Dec): haptic_tap_ok (host-tested) never lets it cut a pattern short
        if (!lv_obj_has_flag(o, UI_PRESS_OWN_HAPTIC)) ui_haptic_tap();   // controls with their own buzz skip it
        return;
    }
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        s_held = o;
        press_anim(o, now, press_in_for(o), PRESS_IN_MS, lv_anim_path_ease_out);
    } else {
        if (s_held == o) s_held = NULL;
        press_anim(o, now, 256, PRESS_OUT_MS, lv_anim_path_overshoot);
    }
}

void ui_press_own_haptic(lv_obj_t *o) { lv_obj_add_flag(o, UI_PRESS_OWN_HAPTIC); }
// Before the button's own action, whichever was added first: the buzz used to wait for it, so the drawer's Messages
// tile, with the most to do on opening, buzzed late (20 Dec)
void ui_press_click(lv_obj_t *o) { lv_obj_add_event_cb(o, press_cb, LV_EVENT_CLICKED | LV_EVENT_PREPROCESS, NULL); }   // press_cb's CLICKED path only clicks

void ui_press_cancel(void)
{
    lv_obj_t *o = s_held;
    s_held = NULL;
    if (o) halo_hide(o);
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
    ui_press_click(o);   // the Click (16 Dec)
    lv_obj_add_event_cb(o, press_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(o, press_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(o, press_cb, LV_EVENT_DELETE, NULL);
}

lv_obj_t *ui_back_button(lv_obj_t *header, const lv_font_t *font, uint32_t rgb, const char *title,
                         lv_event_cb_t cb, void *ud, lv_obj_t **title_out)
{
    lv_obj_t *b = lv_obj_create(header);
    lv_obj_remove_style_all(b);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(b, LV_SIZE_CONTENT, UI_BACK_H);
    lv_obj_set_style_min_width(b, UI_BACK_H, 0);
    lv_obj_set_style_pad_hor(b, 14, 0);
    lv_obj_set_style_pad_column(b, 10, 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 16);   // past the pill on every side
    lv_obj_t *c = lv_label_create(b);
    lv_obj_set_style_text_font(c, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(c, lv_color_hex(0xA0A0A0), 0);
    lv_label_set_text(c, LV_SYMBOL_LEFT);
    lv_obj_t *t = lv_label_create(b);
    lv_obj_set_style_text_font(t, font, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(rgb), 0);
    lv_label_set_text(t, title);
    lv_obj_center(b);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    ui_press_add_halo(b);   // the light pill behind it while pressed, like Music's buttons
    ui_page_follow_hand_up(b);   // a drag from the title still swipes back with the finger (ui_drag)
    if (title_out) *title_out = t;
    return b;
}

void ui_press_add_halo(lv_obj_t *o)
{
    ui_press_add(o);
    lv_obj_add_event_cb(o, halo_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(o, halo_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(o, halo_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(o, halo_cb, LV_EVENT_DELETE, NULL);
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
    for (lv_timer_t *t = lv_timer_get_next(NULL), *n; t; t = n) {   // tapped just before it went: its action goes too (it would use k)
        n = lv_timer_get_next(t);
        if (lv_timer_get_user_data(t) == k) lv_timer_delete(t);
    }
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
