// The frosted button (ui_frost.h)
#include "ui_frost.h"
#include "voicechat_logic.h"
#include "esp_heap_caps.h"
#include "src/core/lv_obj_private.h"
#include "src/draw/lv_draw_private.h"   // the blur reads the strip under the button
#include "src/misc/lv_area_private.h"

// the blur's work area: one, 3 x 58 x 58 (~20 KB, the size Messages' mic had alone), PSRAM, made at the
// first frosted draw and shared by every frosted button (the home mic adds none)
#define UI_FROST_MAX 62   // HOME_BTN_D (3:57 PM)
static uint16_t *s_tmp;

void ui_frost_release(void)
{
    heap_caps_free(s_tmp);
    s_tmp = NULL;
}

static inline uint16_t c565(uint32_t rgb) { return lv_color_to_u16(lv_color_hex(rgb)); }

static void frost_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    const ui_frost_look_t *k = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    if (layer->color_format != LV_COLOR_FORMAT_RGB565 || !layer->draw_buf || layer->opa < LV_OPA_MAX) return;
    if (lv_obj_get_width(o) > UI_FROST_MAX) return;
    if (!s_tmp) s_tmp = heap_caps_malloc((size_t)3 * UI_FROST_MAX * UI_FROST_MAX * 2, MALLOC_CAP_SPIRAM);
    if (!s_tmp) return;
    lv_area_t c;
    if (!lv_area_intersect(&c, &o->coords, &layer->_clip_area)) return;
    if (!lv_area_intersect(&c, &c, &layer->buf_area)) return;
    while (layer->draw_task_head) {   // what's under it, drawn first (LV_OS_NONE: at once)
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    int d = lv_obj_get_width(o);
    uint32_t stride = layer->draw_buf->header.stride / 2;
    uint16_t *p = (uint16_t *)layer->draw_buf->data + (size_t)(c.y1 - layer->buf_area.y1) * stride + (c.x1 - layer->buf_area.x1);
    vc_frost(p, (int)stride, c.x2 - c.x1 + 1, c.y2 - c.y1 + 1, o->coords.x1 + d / 2 - c.x1, o->coords.y1 + d / 2 - c.y1, d / 2,
             k->blur, c565(k->tint), k->tint_a, s_tmp);
}

lv_obj_t *ui_frost_button(lv_obj_t *parent, int d, int cx, int cy, const lv_image_dsc_t *glyph, const ui_frost_look_t *look)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, d, d);
    lv_obj_set_pos(o, cx - d / 2, cy - d / 2);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(o, 1, 0);
    lv_obj_set_style_border_color(o, lv_color_white(), 0);
    lv_obj_set_style_border_opa(o, look->rim_opa, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(look->tint), 0);
    if (look->blur) {
        lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
        lv_obj_add_event_cb(o, frost_cb, LV_EVENT_DRAW_MAIN_BEGIN, (void *)look);
    } else {
        lv_obj_set_style_bg_opa(o, look->tint_a, 0);   // flat: the tint alone, LVGL's own fill
    }
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *im = lv_image_create(o);
    lv_image_set_src(im, glyph);
    lv_obj_set_style_image_recolor(im, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(im);
    return o;
}

static void press_white_cb(lv_event_t *e)
{
    lv_obj_t *glyph = lv_obj_get_child(lv_event_get_current_target(e), 0);
    if (glyph) lv_obj_set_style_image_recolor(glyph, lv_event_get_code(e) == LV_EVENT_PRESSED ? lv_color_hex(0x1C1C1E) : lv_color_white(), 0);
}
void ui_frost_press_white(lv_obj_t *button)
{
    lv_obj_set_style_bg_color(button, lv_color_white(), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_event_cb(button, press_white_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(button, press_white_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(button, press_white_cb, LV_EVENT_PRESS_LOST, NULL);
}
