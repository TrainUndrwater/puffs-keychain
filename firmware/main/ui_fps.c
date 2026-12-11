#include "ui_fps.h"
#include <string.h>
#include "esp_timer.h"
#include "esp_log.h"
#include "lvgl.h"

static const char *TAG = "fps";
typedef struct { int16_t x0, y0, x1, y1; int32_t ms; } fps_stroke_t;
static fps_stroke_t s_st;
static volatile int64_t s_at;            // when the stroke starts, µs; 0 = none
static lv_indev_t *s_in;
static lv_indev_read_cb_t s_real;
static int64_t s_r0, s_render, s_t0;
static int s_frames, s_max, s_slow;
static const char *s_dir;
static lv_timer_t *s_done;

static void read_cb(lv_indev_t *in, lv_indev_data_t *d)
{
    int64_t t0 = s_at;
    if (!t0) { s_real(in, d); return; }
    int64_t t = (esp_timer_get_time() - t0) / 1000;
    if (t < 0) { d->state = LV_INDEV_STATE_RELEASED; d->point.x = s_st.x0; d->point.y = s_st.y0; return; }
    float u = s_st.ms ? (float)t / s_st.ms : 1;
    if (u > 1) u = 1;
    d->point.x = s_st.x0 + (int)((s_st.x1 - s_st.x0) * u);
    d->point.y = s_st.y0 + (int)((s_st.y1 - s_st.y0) * u);
    d->state = t <= s_st.ms ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if (t > s_st.ms + 60) s_at = 0;    // released and read: back to the real screen
}

static void render_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { s_r0 = now; return; }
    if (!s_r0) return;
    int ms = (int)((now - s_r0) / 1000);
    s_render += now - s_r0;
    s_r0 = 0;
    s_frames++;
    if (ms > s_max) s_max = ms;
    if (ms > 50) s_slow++;
}

static void done_cb(lv_timer_t *t)
{
    lv_display_remove_event_cb_with_user_data(lv_display_get_default(), render_cb, (void *)TAG);
    float secs = (esp_timer_get_time() - s_t0) / 1e6f;
    ESP_LOGI(TAG, "swipe %s: %d frames in %.1f s (%.1f fps), render avg %d ms, max %d ms, %d over 50 ms",
             s_dir, s_frames, secs, s_frames / secs, s_frames ? (int)(s_render / 1000 / s_frames) : 0, s_max, s_slow);
    lv_timer_delete(t);
    s_done = NULL;
}

bool ui_fps_swipe(const char *dir)
{
    static const struct { const char *n; fps_stroke_t s; } k[] = {
        { "left",  { 400, 233, 70, 233, 220 } }, { "right", { 70, 233, 400, 233, 220 } },
        { "up",    { 233, 400, 233, 70, 220 } }, { "down",  { 233, 70, 233, 400, 220 } },
    };
    if (s_done) return false;
    int i = 0;
    while (i < 4 && strcmp(k[i].n, dir)) i++;
    if (i == 4) return false;
    if (!s_in) {
        for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
            if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER) { s_in = in; break; }
        if (!s_in) return false;
        s_real = lv_indev_get_read_cb(s_in);
        lv_indev_set_read_cb(s_in, read_cb);
    }
    s_dir = k[i].n;
    s_frames = s_max = s_slow = 0;
    s_render = s_r0 = 0;
    s_st = k[i].s;
    s_t0 = esp_timer_get_time();
    s_at = s_t0 + 20000;
    lv_display_add_event_cb(lv_display_get_default(), render_cb, LV_EVENT_RENDER_START, (void *)TAG);
    lv_display_add_event_cb(lv_display_get_default(), render_cb, LV_EVENT_RENDER_READY, (void *)TAG);
    s_done = lv_timer_create(done_cb, 1200, NULL);   // the swipe, then the page settling
    return true;
}
