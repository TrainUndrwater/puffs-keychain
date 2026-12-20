// ui_meas.c: see ui_meas.h
#include "ui_meas.h"
#include <string.h>
#include "esp_timer.h"
#include "lvgl.h"
#include "use_log.h"

static const char *s_name;
static int64_t s_t0, s_r0;
static int s_frames, s_max, s_first = -1;
static int64_t s_w0, s_wait_us, s_render_us;   // time LVGL stood waiting for the panel's SPI, and all render time

// Render ms vs flush ms (19 Dec, the Alerts pull: is it drawing, e.g. reading a big PSRAM picture, or the
// panel's SPI?): LVGL's own wait for the last strip to go out, summed over the measured frames
static void wait_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_FLUSH_WAIT_START) { s_w0 = now; return; }
    if (s_w0 && s_name) s_wait_us += now - s_w0;
    s_w0 = 0;
}

static void render_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { s_r0 = now; return; }
    if (!s_r0 || !s_name) return;
    int ms = (int)((now - s_r0) / 1000);
    s_render_us += now - s_r0;
    s_r0 = 0;
    if (s_first < 0) s_first = ms;
    s_frames++;
    if (ms > s_max) s_max = ms;
}

void ui_meas_begin(const char *name)
{
    static bool hooked;
    if (!hooked) {
        lv_display_add_event_cb(lv_display_get_default(), render_cb, LV_EVENT_RENDER_START, NULL);
        lv_display_add_event_cb(lv_display_get_default(), render_cb, LV_EVENT_RENDER_READY, NULL);
        lv_display_add_event_cb(lv_display_get_default(), wait_cb, LV_EVENT_FLUSH_WAIT_START, NULL);
        lv_display_add_event_cb(lv_display_get_default(), wait_cb, LV_EVENT_FLUSH_WAIT_FINISH, NULL);
        hooked = true;
    }
    s_name = name;
    s_t0 = esp_timer_get_time();
    s_frames = s_max = 0;
    s_wait_us = s_render_us = 0;
    s_first = -1;
}

void ui_meas_end(const char *name)
{
    if (!s_name || strcmp(name, s_name)) return;
    s_name = NULL;
    int ms = (int)((esp_timer_get_time() - s_t0) / 1000);
    if (ms < 60) return;
    int wait = (int)(s_wait_us / 1000), render = (int)(s_render_us / 1000);
    use_log("%s: %.1f fps (%d frames in %d ms, max %d ms, first %d ms; render %d ms: draw %d, flush wait %d)", name,
            s_frames * 1000.0f / ms, s_frames, ms, s_max, s_first, render, render - wait, wait);
}
