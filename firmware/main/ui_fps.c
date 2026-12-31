#include "ui_fps.h"
#include <string.h>
#include "esp_timer.h"
#include "esp_log.h"
#include "lvgl.h"
#include "ui_touch_tick.h"
#include "ui_meas.h"
#include "touch_note.h"
#include "touch_sig.h"
#include "use_log.h"
#include "app.h"
#include "wake_touch_logic.h"

static const char *TAG = "fps";
typedef struct { int16_t x0, y0, x1, y1; int32_t ms; } fps_stroke_t;
static fps_stroke_t s_st;
static volatile int64_t s_at;            // when the stroke starts, µs; 0 = none
static lv_indev_t *s_in;
static lv_indev_read_cb_t s_real;
static volatile int64_t s_real_press;   // the last real finger down, µs
static int64_t s_r0, s_render, s_t0;
static int s_frames, s_max, s_slow;
static const char *s_dir;
static lv_timer_t *s_done;

static lv_point_t s_down;   // where the touch now down first landed (ui_fps_down_point)
static bool s_down_ok, s_was_down;
static void note_down(const lv_indev_data_t *d)
{
    bool down = d->state == LV_INDEV_STATE_PRESSED;
    if (down && !s_was_down) s_down = d->point;
    s_was_down = down;
    ui_meas_finger(down, d->point.x, d->point.y);
    touch_note_read(down, d->point.x, d->point.y, s_at != 0);
}
static wt_t s_wt;
static volatile bool s_line;
void ui_fps_eat(void) { s_line = true; }
static void eat(lv_indev_data_t *d)   // the touch that wakes the screen only wakes it
{
    const int64_t now = esp_timer_get_time() / 1000;
    if (s_line) { s_line = false; wt_line(&s_wt, now); }
    if (!wt_read(&s_wt, now, d->state == LV_INDEV_STATE_PRESSED, !app_screen_awake() || app_screen_fading())) return;
    d->state = LV_INDEV_STATE_RELEASED;
    lv_display_trigger_activity(NULL);   // what the main loop and the fade wake by
}
static void read_cb(lv_indev_t *in, lv_indev_data_t *d)
{
    int64_t t0 = s_at;
    if (!t0) {
        static tg_t there;
        if (tsig_on()) { d->state = LV_INDEV_STATE_RELEASED; tg_down(&there, 0, true, false, 0, 0, NULL); }   // the chip shows its signal: it isn't asked for a touch
        else {
            s_real(in, d);
            const bool was = there.gone;
            if (!tg_down(&there, esp_timer_get_time(), false, d->state == LV_INDEV_STATE_PRESSED, d->point.x, d->point.y, tsig_ask_glass)) d->state = LV_INDEV_STATE_RELEASED;
            if (there.gone && !was) use_log("glass: a finger that had left was still said to be down, at %d,%d", (int)d->point.x, (int)d->point.y);
        }
        int px, py;
        if (tsig_press_says(d->state == LV_INDEV_STATE_PRESSED, &px, &py) == 1) {   // a resting finger it's being asked about
            d->state = LV_INDEV_STATE_PRESSED;
            d->point = (lv_point_t){ px, py };
        }
        if (d->state == LV_INDEV_STATE_PRESSED) s_real_press = esp_timer_get_time();   // a finger (screen_pass.c)
        eat(d);
        note_down(d);
        return;
    }
    int64_t t = (esp_timer_get_time() - t0) / 1000;
    if (t < 0) { d->state = LV_INDEV_STATE_RELEASED; d->point.x = s_st.x0; d->point.y = s_st.y0; return; }
    float u = s_st.ms ? (float)t / s_st.ms : 1;
    if (u > 1) u = 1;
    d->point.x = s_st.x0 + (int)((s_st.x1 - s_st.x0) * u);
    d->point.y = s_st.y0 + (int)((s_st.y1 - s_st.y0) * u);
    d->state = t <= s_st.ms ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if (d->state == LV_INDEV_STATE_PRESSED) ui_touch_tick_wake();   // made up in front of the real read (ui_touch_tick.c)
    eat(d);
    note_down(d);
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

static void hook(void)   // display lock held: our read in front of the real one (once)
{
    if (s_in) return;
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER) { s_in = in; break; }
    if (!s_in) return;
    s_real = lv_indev_get_read_cb(s_in);
    lv_indev_set_read_cb(s_in, read_cb);
    s_down_ok = true;
}
bool ui_fps_down_point(lv_point_t *p)
{
    if (!s_down_ok || !s_was_down) return false;
    *p = s_down;
    return true;
}
void ui_fps_watch_real(void) { hook(); }
bool ui_fps_made_up(void) { return s_at != 0; }
int64_t ui_fps_real_press_at(void) { return s_real_press; }

static bool stroke_start(const char *name, fps_stroke_t st)
{
    if (s_done) return false;
    hook();
    if (!s_in) return false;
    s_dir = name;
    s_frames = s_max = s_slow = 0;
    s_render = s_r0 = 0;
    s_st = st;
    s_t0 = esp_timer_get_time();
    s_at = s_t0 + 20000;
    lv_display_add_event_cb(lv_display_get_default(), render_cb, LV_EVENT_RENDER_START, (void *)TAG);
    lv_display_add_event_cb(lv_display_get_default(), render_cb, LV_EVENT_RENDER_READY, (void *)TAG);
    s_done = lv_timer_create(done_cb, st.ms + 980, NULL);   // the swipe (220 ms), then the page settling: 1200
    return true;
}

bool ui_fps_swipe(const char *dir)
{
    static const struct { const char *n; fps_stroke_t s; } k[] = {
        { "left",  { 400, 233, 70, 233, 220 } }, { "right", { 70, 233, 400, 233, 220 } },
        { "up",    { 233, 400, 233, 70, 220 } }, { "down",  { 233, 70, 233, 400, 220 } },
    };
    int i = 0;
    while (i < 4 && strcmp(k[i].n, dir)) i++;
    if (i == 4) return false;
    return stroke_start(k[i].n, k[i].s);
}

// Any one-finger stroke (perf runs: a tap on an alert, a card dragged away, a list flick
// from a chosen row): from (x0, y0) to (x1, y1) in ms. The same path as the four swipes.
bool ui_fps_stroke(int x0, int y0, int x1, int y1, int ms)
{
    if (x0 < 0 || x0 > 465 || y0 < 0 || y0 > 465 || x1 < 0 || x1 > 465 || y1 < 0 || y1 > 465 || ms < 20 || ms > 3000) return false;
    return stroke_start("stroke", (fps_stroke_t){ x0, y0, x1, y1, ms });
}
