// now_bars.c: see now_bars.h
#include "now_bars.h"
#include "src/core/lv_obj_private.h"

static struct { lv_obj_t *o; lv_timer_t *timer; bool (*may)(void); uint32_t t; } s;

static void draw(lv_event_t *e)
{
    static const struct { uint16_t step, from; } B[3] = { { 29, 40 }, { 41, 200 }, { 34, 300 } };   // degrees a step: none in time with another
    lv_obj_t *o = lv_event_get_current_target_obj(e);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_white();
    d.radius = 2;
    for (int i = 0; i < 3; i++) {
        const int h = 18 + lv_trigo_sin((int16_t)((B[i].from + s.t * B[i].step) % 360)) * 12 / 32767;   // 6..30
        lv_area_t a = { o->coords.x1 + i * 10, o->coords.y2 + 1 - h, o->coords.x1 + i * 10 + 4, o->coords.y2 };
        lv_draw_rect(lv_event_get_layer(e), &d, &a);
    }
}
static void step(lv_timer_t *t)
{
    (void)t;
    if (!s.may()) return;
    s.t++;
    lv_obj_invalidate(s.o);
}
static void gone(lv_event_t *e)
{
    if (lv_event_get_target(e) != s.o) return;
    lv_timer_delete(s.timer);
    s.o = NULL;
}
lv_obj_t *now_bars(lv_obj_t *par, int x, int y, bool (*may)(void))
{
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, NOW_BARS_W, NOW_BARS_H);
    lv_obj_set_pos(o, x, y);
    lv_obj_add_event_cb(o, draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(o, gone, LV_EVENT_DELETE, NULL);
    if (s.o) lv_timer_delete(s.timer);       // (one card at a time)
    s.o = o;
    s.may = may;
    s.timer = lv_timer_create(step, NOW_BARS_MS, NULL);
    return o;
}
