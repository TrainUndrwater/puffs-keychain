#include "fbtrace.h"
#include <string.h>
#include <stdio.h>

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

// brightness of each probed row inside a flushed area, over columns 133..332 (RGB565 as LVGL drew it)
void fbtrace_probe_rows(uint8_t *luma, const uint8_t *src, int src_stride, int x1, int y1, int x2, int y2)
{
    int cx1 = x1 > 133 ? x1 : 133, cx2 = x2 < 332 ? x2 : 332;
    if (cx1 > cx2) return;
    for (int y = y1 > FB_PROBE_Y0 ? y1 : FB_PROBE_Y0; y <= y2 && y < FB_H; y++) {
        const uint16_t *row = (const uint16_t *)(src + (size_t)(y - y1) * src_stride) + (cx1 - x1);
        uint32_t sum = 0;
        for (int x = 0; x <= cx2 - cx1; x++) {
            uint16_t c = row[x];
            uint32_t r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
            sum += (r * 77 + g * 150 + b * 29) >> 8;
        }
        luma[y - FB_PROBE_Y0] = (uint8_t)(sum / (uint32_t)(cx2 - cx1 + 1));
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

#ifndef FBTRACE_HOST
static uint8_t s_luma[FB_PROBE_N];
static char s_areas[160];
static int s_areas_n, s_past;
static void probe_cb(lv_event_t *e)
{
    const lv_area_t *a = lv_event_get_param(e);
    lv_draw_buf_t *b = lv_display_get_buf_active(lv_event_get_target(e));
    if (!a || !b || !b->data) return;
    if (a->y2 > 465 || a->x2 > 465 || a->y1 < 0 || a->x1 < 0) s_past++;
    if (a->y2 < FB_PROBE_Y0) return;
    fbtrace_probe_rows(s_luma, b->data, (int)b->header.stride, a->x1, a->y1, a->x2, a->y2);
    int n = (int)strlen(s_areas);
    if (s_areas_n++ < 8 && n < (int)sizeof(s_areas) - 24)
        snprintf(s_areas + n, sizeof(s_areas) - n, " %d,%d-%d,%d", (int)a->x1, (int)a->y1, (int)a->x2, (int)a->y2);
}
void fbtrace_probe_start(void)
{
    lv_display_add_event_cb(lv_display_get_default(), probe_cb, LV_EVENT_FLUSH_START, NULL);
}
void fbtrace_probe_log(void)   // display lock held
{
    if (!s_areas_n) return;
    char rows[FB_PROBE_N * 4 + 1];
    int n = 0;
    for (int i = 0; i < FB_PROBE_N; i++) n += snprintf(rows + n, sizeof(rows) - n, "%d ", s_luma[i]);
    ESP_LOGI("fbtrace", "bottom rows %d-465 brightness: %s| %d areas:%s%s | past the edge: %d", FB_PROBE_Y0, rows,
             s_areas_n, s_areas, s_areas_n > 8 ? " ..." : "", s_past);
    s_areas[0] = 0;
    s_areas_n = 0;
}
#endif
