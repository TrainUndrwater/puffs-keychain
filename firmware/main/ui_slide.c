// ui_slide.c: see ui_slide.h
#include "ui_slide.h"
#include <string.h>
#include "esp_heap_caps.h"
#include "src/core/lv_obj_event_private.h"
#include "src/core/lv_obj_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include "ui_drain.h"
#include "watch.h"

int ui_slide_bands(bool call)
{
    if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < UI_SLIDE_ONE_KB * 1024) watch_warm_free();   // Alerts' made-ahead picture goes first
    size_t big = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    return big >= UI_SLIDE_ONE_KB * 1024 && !call ? 1
         : ui_shot_bands_for(466, 466, big, heap_caps_get_free_size(MALLOC_CAP_SPIRAM), UI_SLIDE_FLOOR_KB * 1024);
}
static void draw_cb(lv_event_t *e)
{
    const ui_slide_t *s = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    if (!s->over || !s->pic.n || !layer->draw_buf || layer->color_format != LV_COLOR_FORMAT_RGB565) return;
    const lv_area_t *o = &s->over->coords;
    if (!lv_area_intersect(&c, &layer->_clip_area, o)) return;
    if (!ui_layer_drain(layer, "slide")) return;   // what's under it, drawn first (as ui_backdrop.c)
    int ext = ((int)lv_area_get_width(&s->pic.area) - 466) / 2;   // what the screen draws past its edges
    for (int y = c.y1; y <= c.y2; y++) {
        const uint8_t *row = ui_shot_row(&s->pic, y - o->y1 + ext);
        if (row) memcpy(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * layer->draw_buf->header.stride + (size_t)(c.x1 - layer->buf_area.x1) * 2,
                        row + (size_t)(c.x1 - o->x1 + ext) * 2, (size_t)(c.x2 - c.x1 + 1) * 2);
    }
}
static void cover_cb(lv_event_t *e)   // opaque: nothing under it is drawn
{
    const ui_slide_t *s = lv_event_get_user_data(e);
    lv_cover_check_info_t *info = lv_event_get_param(e);
    if (info->res != LV_COVER_RES_MASKED && s->over && s->pic.n && lv_area_is_in(lv_event_get_cover_area(e), &s->over->coords, 0))
        info->res = LV_COVER_RES_COVER;
}
static void gone_cb(lv_event_t *e)    // its screen went with it still on
{
    ui_slide_t *s = lv_event_get_user_data(e);
    if (s->over == lv_event_get_target_obj(e)) s->over = NULL;
}
bool ui_slide_take(ui_slide_t *s, lv_obj_t *of, lv_obj_t *on, int bands)
{
    if (s->pic.n || s->over || !bands || !ui_shot_take(&s->pic, of, bands)) return false;
    int32_t w = lv_area_get_width(&s->pic.area), h = lv_area_get_height(&s->pic.area);
    if (w < 466 || h < w) { ui_shot_free(&s->pic); return false; }
    lv_obj_t *o = s->over = lv_obj_create(on);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_FLOATING);
    lv_obj_set_size(o, 466, 466);
    lv_obj_set_pos(o, 0, 0);
    lv_obj_add_event_cb(o, draw_cb, LV_EVENT_DRAW_MAIN, s);
    lv_obj_add_event_cb(o, cover_cb, LV_EVENT_COVER_CHECK, s);
    lv_obj_add_event_cb(o, gone_cb, LV_EVENT_DELETE, s);
    lv_obj_update_layout(o);
    return true;
}
void ui_slide_drop(ui_slide_t *s)
{
    if (s->over) lv_obj_delete(s->over);
    s->over = NULL;
    if (s->pic.n) ui_shot_free(&s->pic);
}
