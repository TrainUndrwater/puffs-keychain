// ui_meas.c: see ui_meas.h
#include "ui_meas.h"
#include <string.h>
#include "esp_timer.h"
#include "lvgl.h"
#include "use_log.h"
#include "tear_meter_logic.h"
#include <stdio.h>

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

// how much of the screen each frame redraws (20 Dec: Messages opened at half its closing fps; same sheet, same
// path: is the way up redrawing more?). The display's invalidated areas, summed (overlaps counted twice)
static int64_t s_inv_px;
static tear_sum_t s_tear;   // the tear meter's counts for the running measurement (board.c)
static char s_tag[32];      // ui_meas_tag's words
static bool s_idle;         // the running one is an idle measurement (ui_meas_begin_idle)
static void inv_cb(lv_event_t *e)
{
    const lv_area_t *a = lv_event_get_param(e);
    if (s_name && a) s_inv_px += (int64_t)lv_area_get_width(a) * lv_area_get_height(a);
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
        lv_display_add_event_cb(lv_display_get_default(), inv_cb, LV_EVENT_INVALIDATE_AREA, NULL);
        hooked = true;
    }
    s_name = name;
    s_idle = false;
    s_t0 = esp_timer_get_time();
    s_frames = s_max = 0;
    s_wait_us = s_render_us = 0;
    s_inv_px = 0;
    s_first = -1;
    s_tear = (tear_sum_t){ 0 };
    s_tag[0] = 0;
}

void ui_meas_end(const char *name)
{
    if (!s_name || strcmp(name, s_name)) return;
    s_name = NULL;
    int ms = (int)((esp_timer_get_time() - s_t0) / 1000);
    if (ms < 60) return;
    int wait = (int)(s_wait_us / 1000), render = (int)(s_render_us / 1000);
    use_log("%s: %.1f fps, %d kpx/fr (%d frames in %d ms, max %d ms, first %d ms; render %d ms: draw %d, flush wait %d)", name,
            s_frames * 1000.0f / ms, s_frames ? (int)(s_inv_px / s_frames / 1000) : 0, s_frames, ms, s_max, s_first, render, render - wait, wait);
    if (s_tear.frames)   // only a tear meter build has these (board.c)
        use_log("tear: %s%s%s %u frames, %.1f fps, %d%% at risk, %d%% waited, us/row %d", name, s_tag[0] ? " " : "", s_tag,
                (unsigned)s_tear.frames, s_tear.frames * 1000.0f / ms, tear_pct(s_tear.risk, s_tear.judged),
                tear_pct(s_tear.waited, s_tear.frames), tear_us_row(&s_tear));
}

// board.c's verdict on the frame just sent (LVGL task, display lock held), added to the running measurement
void ui_meas_tear_frame(int rows, int d_us, int risk, bool waited)
{
    if (s_name) tear_sum_add(&s_tear, rows, d_us, risk, waited);
}

// a measurement is running (an idle one doesn't count: anything may take its place)
bool ui_meas_busy(void) { return s_name != NULL && !s_idle; }

// the face's loop on home (tear meter): measured only while nothing else is, and given up to any begin
void ui_meas_begin_idle(const char *name)
{
    if (s_name) return;
    ui_meas_begin(name);
    s_idle = true;
}

// words after the running measurement's name in its tear line ("open", "Settings open"); a new begin clears them
void ui_meas_tag(const char *a, const char *b)
{
    if (!s_name) return;
    snprintf(s_tag, sizeof(s_tag), "%s%s%s", a ? a : "", a && b ? " " : "", b ? b : "");
}

// the end, the tear line saying how it went ("open", "back"); nothing if another is running
void ui_meas_end_as(const char *name, const char *a, const char *b)
{
    if (!s_name || strcmp(name, s_name)) return;
    ui_meas_tag(a, b);
    ui_meas_end(name);
}

// a list's scroll, finger and momentum, as one measurement named by the list's user data
static void scroll_cb(lv_event_t *e)
{
    const char *name = lv_event_get_user_data(e);
    if (lv_event_get_code(e) == LV_EVENT_SCROLL_BEGIN) {
        if (!s_name || strcmp(s_name, name)) ui_meas_begin(name);   // (a second begin in the same scroll: kept going)
    } else ui_meas_end(name);
}
void ui_meas_scroll(lv_obj_t *list, const char *name)
{
    if (!list) return;
    lv_obj_add_event_cb(list, scroll_cb, LV_EVENT_SCROLL_BEGIN, (void *)name);
    lv_obj_add_event_cb(list, scroll_cb, LV_EVENT_SCROLL_END, (void *)name);
}

// a change with no end of its own: measured for ms, then logged (a later begin takes its place, as always)
static void for_done(lv_timer_t *t) { ui_meas_end(lv_timer_get_user_data(t)); }
void ui_meas_for(const char *name, int ms)
{
    ui_meas_begin(name);
    lv_timer_t *t = lv_timer_create(for_done, ms, (void *)name);
    if (t) lv_timer_set_repeat_count(t, 1);
}

// a state seen frame by frame (a page still sliding): begins as it turns true, ends as it turns false
void ui_meas_track(bool *was, bool now, const char *name)
{
    if (now == *was) return;
    *was = now;
    if (now) ui_meas_begin(name);
    else ui_meas_end(name);
}
