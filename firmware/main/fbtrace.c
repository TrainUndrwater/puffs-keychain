#include "fbtrace.h"
#include <string.h>

#define FB_W 466
#define FB_H 466

// one flushed area into the copy, clipped to the screen (no LVGL: the host tests compile this)
void fbtrace_copy(uint16_t *dst, const uint8_t *src, int src_stride, int x1, int y1, int x2, int y2)
{
    int cx1 = x1 < 0 ? 0 : x1, cx2 = x2 >= FB_W ? FB_W - 1 : x2;
    for (int y = y1; y <= y2; y++) {
        if (y < 0 || y >= FB_H || cx1 > cx2) continue;
        const uint8_t *row = src + (size_t)(y - y1) * src_stride + (size_t)(cx1 - x1) * 2;
        memcpy(dst + (size_t)y * FB_W + cx1, row, (size_t)(cx2 - cx1 + 1) * 2);
    }
}

#ifndef FBTRACE_HOST
#include "lvgl.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
static uint16_t *s_fb;
static void flush_cb(lv_event_t *e)
{
    const lv_area_t *a = lv_event_get_param(e);
    lv_display_t *d = lv_event_get_target(e);
    lv_draw_buf_t *b = lv_display_get_buf_active(d);
    if (!s_fb || !a || !b || !b->data) return;
    // in partial mode the active buffer holds just this area, rows b->header.stride apart
    fbtrace_copy(s_fb, b->data, (int)b->header.stride, a->x1, a->y1, a->x2, a->y2);
}
bool fbtrace_set(bool on)
{
    lv_display_t *d = lv_display_get_default();
    if (on && !s_fb) {
        s_fb = heap_caps_calloc(1, FB_W * FB_H * 2, MALLOC_CAP_SPIRAM);
        if (!s_fb) return false;
        lv_display_add_event_cb(d, flush_cb, LV_EVENT_FLUSH_START, NULL);
        lv_obj_invalidate(lv_screen_active());
        lv_obj_invalidate(lv_layer_top());
    } else if (!on && s_fb) {
        lv_display_remove_event_cb_with_user_data(d, flush_cb, NULL);
        heap_caps_free(s_fb);
        s_fb = NULL;
    }
    ESP_LOGI("fbtrace", "%s", s_fb ? "on: copying every flush" : "off");
    return true;
}
const uint16_t *fbtrace_buf(void) { return s_fb; }
#endif
