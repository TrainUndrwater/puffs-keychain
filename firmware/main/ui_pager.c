// ui_pager.c: see ui_pager.h
#include "ui_touch_tick.h"
#include "ui_pager.h"
#include "ui_press.h"
#include "gesture_physics.h"
#include "ui_carousel.h"
#include "src/core/lv_obj_event_private.h"   // lv_hit_test_info_t
#include "nav.h"

static ui_pager_t *s_held;   // the one with the finger, or NULL
bool ui_pager_dragging(void) { return s_held != NULL; }

lv_obj_t *ui_dots_create(lv_obj_t *parent, int n)
{
    lv_obj_t *dots = lv_obj_create(parent);
    lv_obj_remove_style_all(dots);
    lv_obj_set_size(dots, LV_SIZE_CONTENT, 10);
    lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(dots, UI_DOT_W, 0);
    lv_obj_remove_flag(dots, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    for (int i = 0; i < n; i++) {
        lv_obj_t *d = lv_obj_create(dots);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, UI_DOT_W, UI_DOT_W);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, lv_color_white(), 0);
        lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_shadow_width(d, 4, 0);   // the same soft shadow as Sonos' text
        lv_obj_set_style_shadow_offset_y(d, 1, 0);
        lv_obj_set_style_shadow_opa(d, LV_OPA_40, 0);
    }
    lv_obj_align(dots, LV_ALIGN_TOP_MID, 0, UI_DOTS_Y);
    ui_dots_set(dots, 0);
    return dots;
}

void ui_dots_set(lv_obj_t *dots, int cur)
{
    int n = (int)lv_obj_get_child_count(dots);
    for (int i = 0; i < n; i++) {
        lv_obj_t *d = lv_obj_get_child(dots, i);
        lv_obj_set_width(d, i == cur ? UI_DOT_LONG : UI_DOT_W);
        lv_obj_set_style_bg_opa(d, i == cur ? LV_OPA_COVER : 102, 0);
    }
}

static void strip_apply(void *o, int32_t v)
{
    ui_pager_t *pg = o;
    pg->off = v;
    lv_obj_set_style_translate_x(pg->strip, v, 0);
}

static void turn(ui_pager_t *pg, int page, float v)
{
    page = LV_CLAMP(0, page, pg->n - 1);
    bool moved = page != pg->cur;
    pg->cur = page;
    ui_dots_set(pg->dots, page);
    ui_carousel_settle(pg, strip_apply, NULL, pg->off, page, UI_PAGER_W, v);   // Sonos' own spring (the shared carousel)
    if (moved && pg->changed) pg->changed(page);
}

void ui_pager_go(ui_pager_t *pg, int page, bool slide)
{
    if (slide) { turn(pg, page, 0); return; }
    gp_spring_stop(pg);
    pg->mode = -1;   // a finger already down isn't a swipe of this showing
    if (s_held == pg) s_held = NULL;   // left held, it would keep every app's pull down off
    pg->cur = LV_CLAMP(0, page, pg->n - 1);
    strip_apply(pg, -UI_PAGER_W * pg->cur);
    ui_dots_set(pg->dots, pg->cur);
}

static void tick(lv_timer_t *t)
{
    ui_pager_t *pg = lv_timer_get_user_data(t);
    lv_indev_t *in = lv_indev_get_next(NULL);
    while (in && lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) in = lv_indev_get_next(in);
    if (!in) return;
    if (!pg->strip || lv_indev_get_state(in) != LV_INDEV_STATE_PRESSED) {
        if (pg->mode == 2) {
            float v = ui_drag_velocity(&pg->g);
            turn(pg, ui_carousel_target(pg->off, v, pg->start, pg->n, UI_PAGER_W), v);   // one page a swipe (ui_carousel)
        }
        pg->mode = 0;
        if (s_held == pg) s_held = NULL;
        ui_touch_tick_idle(t);   // till the next press
        return;
    }
    if (pg->mode == -1) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (pg->mode == 0) {
        // on the glass, nothing on the top layer over it (the camera player), and the press is on these pages
        lv_obj_t *over = lv_indev_search_obj(lv_layer_top(), &p);
        lv_obj_t *hit = NULL;
        if (lv_obj_is_visible(pg->strip) && (!over || over == lv_layer_top()))
            for (hit = lv_indev_search_obj(lv_screen_active(), &p); hit && hit != pg->strip; hit = lv_obj_get_parent(hit)) {}
        if (!hit) { pg->mode = -1; return; }
        pg->mode = 1;
        pg->p0 = p;
        return;
    }
    if (pg->mode == 1) {
        int dx = LV_ABS(p.x - pg->p0.x), dy = LV_ABS(p.y - pg->p0.y);
        if (dx < 8 && dy < 8) return;            // still a tap
        if (dx <= dy || nav_pull_down_on() || s_held) { pg->mode = -1; return; } // the page's own scroll, or the pull down that closes the app
        pg->mode = 2;
        s_held = pg;
        ui_press_cancel();                       // the card under the finger: no press, no click
        lv_indev_reset(in, NULL);
        lv_indev_wait_release(in);
        gp_spring_stop(pg);
        pg->off0 = pg->off;
        pg->start = pg->cur;
        ui_drag_begin(&pg->g, pg->p0.x);
    }
    strip_apply(pg, (int32_t)ui_carousel_follow(pg->off0 + ui_drag_move(&pg->g, p.x), pg->n, UI_PAGER_W));   // 1:1, ends stretch
}

static void page_hit(lv_event_t *e)   // downwards only: not over the page beside it
{
    lv_hit_test_info_t *h = lv_event_get_hit_test_info(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    if (h->point->x < a.x1 || h->point->x > a.x2 || h->point->y < a.y1) h->res = false;
}
void ui_pager_create(ui_pager_t *pg, lv_obj_t *parent, int n, void (*changed)(int page))
{
    *pg = (ui_pager_t){ .n = LV_MIN(n, UI_PAGER_MAX), .changed = changed, .tick = pg->tick };
    pg->strip = lv_obj_create(parent);
    lv_obj_remove_style_all(pg->strip);
    lv_obj_set_size(pg->strip, UI_PAGER_W * pg->n, 466);
    lv_obj_remove_flag(pg->strip, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < pg->n; i++) {   // each page is its own list: up and down scrolls it, with the shared stretch
        lv_obj_t *o = lv_obj_create(pg->strip);
        lv_obj_remove_style_all(o);
        lv_obj_set_size(o, UI_PAGER_W, UI_DOTS_FOOT);   // nothing of it under the dots, so nothing there is drawn again as it scrolls...
        lv_obj_set_ext_click_area(o, 466 - UI_DOTS_FOOT);   // ...and a finger there is still its own
        lv_obj_add_flag(o, LV_OBJ_FLAG_ADV_HITTEST);
        lv_obj_add_event_cb(o, page_hit, LV_EVENT_HIT_TEST, NULL);
        lv_obj_set_pos(o, UI_PAGER_W * i, 0);
        lv_obj_set_scroll_dir(o, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_OFF);
        lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM);
        ui_scroll_rubber(o);
        pg->page[i] = o;
    }
    lv_obj_t *f = lv_obj_create(parent);   // the last rows of them fade to black
    lv_obj_remove_style_all(f);
    lv_obj_set_pos(f, 0, UI_DOTS_FADE);
    lv_obj_set_size(f, UI_PAGER_W, UI_DOTS_FOOT - UI_DOTS_FADE);
    lv_obj_set_style_bg_color(f, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_color(f, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_dir(f, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(f, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(f, LV_OPA_COVER, 0);
    lv_obj_remove_flag(f, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);   // the page under it has the finger
    pg->dots = ui_dots_create(parent, pg->n);
    if (!pg->tick) pg->tick = ui_touch_tick_create(tick, pg);   // 10 ms while a finger is down
}
void ui_pager_gone(ui_pager_t *pg)
{
    gp_spring_stop(pg);
    if (s_held == pg) s_held = NULL;
    *pg = (ui_pager_t){ .tick = pg->tick };
}
