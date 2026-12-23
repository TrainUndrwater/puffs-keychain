#include "ui_arcbar.h"
#include <stdlib.h>
#include "ui_arcbar_logic.h"

// the strip the arc sits in, in the list's own frame (a 466 x 466 scroller at 0,0): x 431..466, y 132..334 with the
// round ends; a little spare all round
#define AB_X       426
#define AB_Y       128
#define AB_W       40
#define AB_H       210
#define AB_CX      233
#define AB_CY      233
#define AB_WIDTH   7
#define AB_R       (226 + (AB_WIDTH + 1) / 2)   // LVGL's radius is the outer edge: the middle of the 7 px at 226
#define AB_TRACK   66                           // 26%
#define AB_HOLD_MS 500
#define AB_FADE_MS 300

typedef struct {
    lv_obj_t *list, *bar;
    arcbar_thumb_t th;
    uint8_t opa;
    bool light;
} ab_t;

static void list_cb(lv_event_t *e);
static bool s_off;   // ui_arcbar_enable(false): the screen pass's A/B
void ui_arcbar_enable(bool on) { s_off = !on; }

static void draw_cb(lv_event_t *e)
{
    ab_t *a = lv_event_get_user_data(e);
    if (!a->list || !a->opa || !a->th.show || lv_obj_has_flag(a->list, LV_OBJ_FLAG_HIDDEN)) return;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(a->bar, &c);
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = c.x1 + AB_CX - AB_X;
    d.center.y = c.y1 + AB_CY - AB_Y;
    d.radius = AB_R;
    d.width = AB_WIDTH;
    d.rounded = 1;
    d.color = a->light ? lv_color_black() : lv_color_white();
    d.start_angle = arcbar_deg(-ARCBAR_SPAN / 2);
    d.end_angle = arcbar_deg(ARCBAR_SPAN / 2);
    d.opa = (lv_opa_t)((AB_TRACK * a->opa) / 255);
    lv_draw_arc(layer, &d);
    d.start_angle = arcbar_deg(a->th.a0);
    d.end_angle = arcbar_deg(a->th.a1);
    if (d.start_angle == d.end_angle) d.end_angle = (d.end_angle + 1) % 360;
    d.opa = a->opa;
    lv_draw_arc(layer, &d);
}

static void fade_exec(void *v, int32_t opa)
{
    ab_t *a = v;
    if ((uint8_t)opa == a->opa) return;
    a->opa = (uint8_t)opa;
    if (a->bar) lv_obj_invalidate(a->bar);
}

static void fade_later(ab_t *a)
{
    lv_anim_delete(a, fade_exec);
    if (!a->opa) return;
    lv_anim_t an;
    lv_anim_init(&an);
    lv_anim_set_var(&an, a);
    lv_anim_set_exec_cb(&an, fade_exec);
    lv_anim_set_values(&an, a->opa, 0);
    lv_anim_set_delay(&an, AB_HOLD_MS);
    lv_anim_set_duration(&an, AB_FADE_MS);
    lv_anim_start(&an);
}

static void show(ab_t *a)
{
    arcbar_thumb_t th;
    arcbar_thumb(lv_obj_get_scroll_y(a->list), lv_obj_get_scroll_bottom(a->list), lv_obj_get_height(a->list), &th);
    lv_anim_delete(a, fade_exec);
    uint8_t opa = th.show ? 255 : 0;
    if (opa == a->opa && th.show == a->th.show && th.a0 == a->th.a0 && th.a1 == a->th.a1) return;
    a->th = th;
    a->opa = opa;
    lv_obj_invalidate(a->bar);   // the strip only
}

static bool finger_on(lv_obj_t *list)   // a finger's scroll, or its glide: not a scroll by code (a new message)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_scroll_obj(i) == list) return true;
    return false;
}

static void list_cb(lv_event_t *e)
{
    ab_t *a = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCROLL) {
        if (s_off) return;
        if (a->opa || finger_on(a->list)) show(a);
    } else if (code == LV_EVENT_SCROLL_END) {
        fade_later(a);
    } else if (code == LV_EVENT_DELETE) {
        lv_anim_delete(a, fade_exec);
        lv_obj_t *b = a->bar;
        a->list = NULL;
        if (b) lv_obj_delete(b);   // its DELETE frees a
    }
}

static void bar_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_DRAW_MAIN) { draw_cb(e); return; }
    if (lv_event_get_code(e) != LV_EVENT_DELETE) return;
    ab_t *a = lv_event_get_user_data(e);
    lv_anim_delete(a, fade_exec);
    a->bar = NULL;
    if (a->list) lv_obj_remove_event_cb_with_user_data(a->list, list_cb, a);
    free(a);
}

static ab_t *find(lv_obj_t *list)
{
    if (!list) return NULL;
    uint32_t n = lv_obj_get_event_count(list);
    for (uint32_t i = 0; i < n; i++) {
        lv_event_dsc_t *d = lv_obj_get_event_dsc(list, i);
        if (lv_event_dsc_get_cb(d) == list_cb) return lv_event_dsc_get_user_data(d);
    }
    return NULL;
}

void ui_arcbar_attach(lv_obj_t *list)
{
    if (!list || find(list)) return;
    ab_t *a = calloc(1, sizeof(*a));
    if (!a) return;
    a->list = list;
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);   // the straight bar goes
    lv_obj_t *b = a->bar = lv_obj_create(lv_obj_get_parent(list));
    lv_obj_remove_style_all(b);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE | LV_OBJ_FLAG_SCROLLABLE |
                          LV_OBJ_FLAG_SCROLL_ON_FOCUS | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_pos(b, lv_obj_get_x_aligned(list) + AB_X, lv_obj_get_y_aligned(list) + AB_Y);
    lv_obj_set_size(b, AB_W, AB_H);
    lv_obj_add_event_cb(b, bar_cb, LV_EVENT_DRAW_MAIN, a);
    lv_obj_add_event_cb(b, bar_cb, LV_EVENT_DELETE, a);
    lv_obj_add_event_cb(list, list_cb, LV_EVENT_SCROLL, a);
    lv_obj_add_event_cb(list, list_cb, LV_EVENT_SCROLL_END, a);
    lv_obj_add_event_cb(list, list_cb, LV_EVENT_DELETE, a);
}

void ui_arcbar_set_light(lv_obj_t *list, bool light)
{
    ab_t *a = find(list);
    if (!a || a->light == light) return;
    a->light = light;
    if (a->opa) lv_obj_invalidate(a->bar);
}

void ui_arcbar_flash(lv_obj_t *list)
{
    ab_t *a = find(list);
    if (!a) return;
    show(a);
    fade_later(a);
}
