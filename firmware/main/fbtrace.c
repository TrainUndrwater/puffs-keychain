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

void fbtrace_probe_rgb(uint16_t *rgb, const uint8_t *src, int src_stride, int x1, int y1, int x2, int y2)
{
    int cx1 = x1 > 133 ? x1 : 133, cx2 = x2 < 332 ? x2 : 332;
    if (cx1 > cx2) return;
    for (int y = y1 > FB_RGB_Y0 ? y1 : FB_RGB_Y0; y <= y2 && y < FB_H; y++) {
        const uint16_t *row = (const uint16_t *)(src + (size_t)(y - y1) * src_stride) + (cx1 - x1);
        uint32_t r = 0, g = 0, b = 0, n = (uint32_t)(cx2 - cx1 + 1);
        for (int x = 0; x <= cx2 - cx1; x++) { uint16_t c = row[x]; r += c >> 11; g += (c >> 5) & 63; b += c & 31; }
        rgb[y - FB_RGB_Y0] = (uint16_t)(((r / n) << 11) | ((g / n) << 5) | (b / n));
    }
}

#ifndef FBTRACE_HOST
#include "sdkconfig.h"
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
static uint16_t s_rgb[FB_RGB_N];
void fbtrace_rgb_log(const char *why)
{
    char out[FB_RGB_N * 12 + 1];
    int n = 0, shown = 0;
    out[0] = 0;
    for (int i = 0; i < FB_RGB_N && n < (int)sizeof(out) - 12; i++) {
        uint16_t c = s_rgb[i];
        if (((c >> 11) << 3) + (((c >> 5) & 63) << 2) + ((c & 31) << 3) < 24) continue;   // black
        n += snprintf(out + n, sizeof(out) - n, " %d:%06X", FB_RGB_Y0 + i,
                      (unsigned)((((c >> 11) << 3) << 16) | ((((c >> 5) & 63) << 2) << 8) | ((c & 31) << 3)));
        shown++;
    }
    ESP_LOGI("fbtrace", "%s: rows %d-465 as LVGL last sent them, not black:%s", why, FB_RGB_Y0, shown ? out : " none");
}
static char s_areas[160];
static int s_areas_n, s_past;
static void probe_cb(lv_event_t *e)
{
    const lv_area_t *a = lv_event_get_param(e);
    lv_draw_buf_t *b = lv_display_get_buf_active(lv_event_get_target(e));
    if (!a || !b || !b->data) return;
    if (a->y2 > 465 || a->x2 > 465 || a->y1 < 0 || a->x1 < 0) s_past++;
    if (a->y2 >= FB_RGB_Y0) fbtrace_probe_rgb(s_rgb, b->data, (int)b->header.stride, a->x1, a->y1, a->x2, a->y2);
    if (a->y2 < FB_PROBE_Y0) return;
    fbtrace_probe_rows(s_luma, b->data, (int)b->header.stride, a->x1, a->y1, a->x2, a->y2);
    int n = (int)strlen(s_areas);
    if (s_areas_n++ < 8 && n < (int)sizeof(s_areas) - 24)
        snprintf(s_areas + n, sizeof(s_areas) - n, " %d,%d-%d,%d", (int)a->x1, (int)a->y1, (int)a->x2, (int)a->y2);
}
#if CONFIG_PUFFS_EDGE_REDRAW_LOG
#include "esp_timer.h"
#include "esp_debug_helpers.h"
#include "core/lv_obj_class_private.h"
static const char *cls(const lv_obj_t *o) { const lv_obj_class_t *c = lv_obj_get_class(o); return c && c->name ? c->name : "?"; }
static int s_edge_n;
static void edge_walk(lv_obj_t *o, const lv_area_t *a, int depth, int *shown)
{
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n && *shown < 6; i++) {
        lv_obj_t *c = lv_obj_get_child(o, i);
        if (lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) continue;
        lv_area_t r;
        lv_obj_get_coords(c, &r);
        // mostly off the left edge or a sliver at it; not the full-width pages and screens
        if (r.x1 <= 1 && r.x2 - r.x1 < 466 && (r.x1 < 0 || r.x2 < 40) && r.y1 <= a->y2 && r.y2 >= a->y1) {
            char chain[96] = "";
            int k = 0;
            for (lv_obj_t *p = lv_obj_get_parent(c); p && k < 4; p = lv_obj_get_parent(p), k++) {
                size_t m = strlen(chain);
                snprintf(chain + m, sizeof(chain) - m, "%s%s", k ? "<" : "", cls(p));
            }
            bool anim = lv_anim_get(c, NULL) != NULL;
            ESP_LOGI("fbtrace", "  edge: %s at %d,%d-%d,%d depth %d%s%s, in %s", cls(c), (int)r.x1, (int)r.y1, (int)r.x2, (int)r.y2,
                     depth, anim ? ", animating" : "",
                     lv_obj_check_type(c, &lv_label_class) ? (const char *)" (label)" : "", chain);
            (*shown)++;
        }
        edge_walk(c, a, depth + 1, shown);
    }
}
static void edge_cb(lv_event_t *e)
{
    const lv_area_t *a = lv_event_get_param(e);
    if (!a || a->x2 > 1) return;
    s_edge_n++;
    static int64_t last;
    int64_t now = esp_timer_get_time();
    if (now - last < 1000000) return;
    last = now;
    ESP_LOGI("fbtrace", "edge redraw %d,%d-%d,%d (%d in the last second); screen %p", (int)a->x1, (int)a->y1, (int)a->x2,
             (int)a->y2, s_edge_n, (void *)lv_screen_active());
    s_edge_n = 0;
    esp_backtrace_print(12);   // who asked for it: decode the addresses with addr2line on the Mac
    int shown = 0;
    edge_walk(lv_screen_active(), a, 1, &shown);
    edge_walk(lv_layer_top(), a, 1, &shown);
}
#endif
void fbtrace_probe_start(void)
{
    lv_display_add_event_cb(lv_display_get_default(), probe_cb, LV_EVENT_FLUSH_START, NULL);
#if CONFIG_PUFFS_EDGE_REDRAW_LOG
    lv_display_add_event_cb(lv_display_get_default(), edge_cb, LV_EVENT_INVALIDATE_AREA, NULL);
#endif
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
