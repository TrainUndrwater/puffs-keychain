// ui_meas.c: see ui_meas.h
#include "ui_meas.h"
#include <string.h>
#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_freertos_hooks.h"   // after FreeRTOS.h
#include "lvgl.h"
#include "use_log.h"
#include "tear_meter_logic.h"
#include "core_load.h"
#include "live.h"
#include <stdio.h>

static const char *s_name;
static DRAM_ATTR volatile bool s_looks;   // something is measured (look_tick)
#define LVGL_CORE 0         // main.c: lv_adapter_cfg.task_core_id
static int64_t s_t0, s_r0;
static int s_frames, s_max, s_first = -1;
static int64_t s_seen;      // the last picture's end; a finger that then holds still moves it along (nothing to draw)
static int s_gap;           // ms, the longest wait between two pictures (29 Dec): a stop an average hides
// Time with nothing to draw isn't speed (31 Dec: "0.3 fps" was a screen asleep for six minutes). Counted only where it is sure:
// the touch's reads kept coming (so LVGL had its turn) for STILL_RUN_US and nothing was asked for, or ASLEEP_US and more with
// no ask at all. Said in the line, so a stop is never hidden
#define STILL_RUN_US 150000
#define ASLEEP_US    2000000
static int64_t s_still_us, s_run_us;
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
static core_load_t s_load;  // who had the cores as it began (core_load.h)
static bool s_loads;        // it is to be said: in a talk, or a Messages scroll
static bool s_idle;         // the running one is an idle measurement (ui_meas_begin_idle)
static bool s_asked;         // something is to be drawn since the last picture
static void still_ends(void)   // something is asked for, or the measurement is over
{
    if (s_asked) return;
    int64_t quiet = esp_timer_get_time() - s_seen;
    if (s_run_us >= STILL_RUN_US) s_still_us += s_run_us;
    if (quiet >= ASLEEP_US) s_still_us += quiet;
    s_run_us = 0;
}
static void inv_cb(lv_event_t *e)
{
    const lv_area_t *a = lv_event_get_param(e);
    still_ends();
    s_asked = true;
    if (s_name && a) s_inv_px += (int64_t)lv_area_get_width(a) * lv_area_get_height(a);
}

// What had LVGL's core during a stop (29 Dec, Alerts stood still twice as it closed: 251 ms in one picture, 338 ms between
// two, and nothing said why). While something is measured, who runs there is looked at every 10 ms; the longest stop of
// STOP_MS or more names them. "lvgl": its own work; IDLE0: it waited for something; another: that one was in its way;
// "flash": a write or erase had both cores' code stopped. From the tick's interrupt, which sees whom it stopped: a timer's
// callback runs in the esp_timer task, on this very core, and only ever saw itself ("esp_tim 100%", 29 Dec)
#define STOP_MS 120
#define RAN_N   64
static DRAM_ATTR char s_ran[RAN_N][8];
static volatile uint32_t s_ran_n;
static int s_stop;          // the longest one named, ms
static char s_who[72];
extern bool spi_flash_cache_enabled(void);   // spi_flash's own (esp_private/cache_utils.h: not among main's includes)
static void IRAM_ATTR look_tick(void)
{
    static DRAM_ATTR int n;
    static const DRAM_ATTR char FLASH[8] = "flash";
    if (!s_looks || ++n < 10) return;
    n = 0;
    char *to = s_ran[s_ran_n % RAN_N];
    if (!spi_flash_cache_enabled()) for (int i = 0; i < 8; i++) to[i] = FLASH[i];
    else {
        TaskHandle_t t = xTaskGetCurrentTaskHandleForCore(LVGL_CORE);
        strlcpy(to, t ? pcTaskGetName(t) : "?", sizeof(s_ran[0]));
    }
    s_ran_n++;
}
static void who_ran(int ms, const char *what)   // over the last ms
{
    if (ms < STOP_MS || ms <= s_stop) return;
    s_stop = ms;
    uint32_t end = s_ran_n;
    int n = ms / 10, at = snprintf(s_who, sizeof(s_who), ", longest %s:", what);
    if (n > RAN_N) n = RAN_N;
    if ((uint32_t)n > end) n = (int)end;
    for (int i = 0; i < n; i++) {   // each name once, how often of n
        const char *a = s_ran[(end - 1 - i) % RAN_N];
        int k = 0, before = 0;
        for (int j = 0; j < n; j++) if (!strcmp(a, s_ran[(end - 1 - j) % RAN_N])) { k++; before += j < i; }
        if (!before && k * 8 >= n && at < (int)sizeof(s_who)) at += snprintf(s_who + at, sizeof(s_who) - at, " %s %d%%", a, k * 100 / n);
    }
}

static void render_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { s_r0 = now; return; }
    if (!s_r0 || !s_name) return;
    int ms = (int)((now - s_r0) / 1000);
    s_render_us += now - s_r0;
    s_r0 = 0;
    s_asked = false;
    if (s_frames && (int)((now - s_seen) / 1000) > s_gap) s_gap = (int)((now - s_seen) / 1000);   // not before the first
    if (ms >= STOP_MS) who_ran(ms, "picture");
    else if (s_frames) who_ran((int)((now - s_seen) / 1000), "wait");
    s_seen = now;
    if (s_first < 0) s_first = ms;
    s_frames++;
    if (ms > s_max) s_max = ms;
}

#define STILL_US 60000      // a slow finger gives the same point twice; longer than this it holds still
static void still_read(int64_t now)   // a read with nothing to draw; one that came late isn't counted: something had LVGL's core
{
    if (!s_asked && now - s_seen < STILL_US) s_run_us += now - s_seen;
    s_seen = now;
}
#define STILL_PX 2          // a resting finger's point trembles this much, and a sheet moves by twos: nothing to draw
void ui_meas_finger(bool down, int x, int y)   // ui_fps.c, each read of the touch (the LVGL task): none come while it's stuck
{
    static int lx, ly;
    static int64_t since;
    int64_t now = esp_timer_get_time();
    if (!down && !s_asked) still_read(now);   // nothing to draw is no stop (31 Dec: a new cover's fade waited for its first colour that shows, 211-371 ms)
    if (!down || x - lx > STILL_PX || lx - x > STILL_PX || y - ly > STILL_PX || ly - y > STILL_PX) { lx = x; ly = y; since = now; return; }
    if (now - since > STILL_US) still_read(now);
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
        esp_register_freertos_tick_hook_for_cpu(look_tick, LVGL_CORE);
        hooked = true;
    }
    s_ran_n = 0;
    s_stop = 0;
    s_who[0] = 0;
    s_name = name;
    s_looks = true;
    s_idle = false;
    s_t0 = s_seen = esp_timer_get_time();
    s_still_us = s_run_us = 0;
    s_frames = s_max = s_gap = 0;
    s_wait_us = s_render_us = 0;
    s_inv_px = 0;
    s_first = -1;
    s_tear = (tear_sum_t){ 0 };
    s_tag[0] = 0;
    s_loads = core_load_due(name, live_busy());
    if (s_loads) core_load_take(&s_load);
}

bool ui_meas_take(const char *name, ui_meas_took_t *o)
{
    if (!s_name || strcmp(name, s_name)) return false;
    s_name = NULL;
    s_looks = false;
    *o = (ui_meas_took_t){ .frames = s_frames, .draw_ms = (int)((s_render_us - s_wait_us) / 1000) };
    return true;
}

void ui_meas_end(const char *name)
{
    if (!s_name || strcmp(name, s_name)) return;
    s_name = NULL;
    s_looks = false;
    int ms = (int)((esp_timer_get_time() - s_t0) / 1000);
    if (ms < 60) return;
    still_ends();
    const int still = (int)(s_still_us / 1000), moved = ms - still > 1 ? ms - still : 1;
    char quiet[32] = "";
    if (still) snprintf(quiet, sizeof(quiet), ", still %d ms", still);
    if (s_frames < 3) {   // no speed in one or two pictures
        use_log("%s: %d pictures in %d ms, too few to count, gap %d ms%s%s", name, s_frames, ms, s_gap, quiet, s_who);
        return;
    }
    int wait = (int)(s_wait_us / 1000), render = (int)(s_render_us / 1000);
    use_log("%s: %.1f fps, %d kpx/fr (%d frames in %d ms, max %d ms, first %d ms; render %d ms: draw %d, flush wait %d), gap %d ms%s%s", name,
            s_frames * 1000.0f / moved, s_frames ? (int)(s_inv_px / s_frames / 1000) : 0, s_frames, ms, s_max, s_first, render, render - wait, wait, s_gap, quiet, s_who);
    if (s_tear.frames)   // only a tear meter build has these (board.c)
        use_log("tear: %s%s%s %u frames, %.1f fps, %d%% at risk, %d%% waited, us/row %d, rows %d", name, s_tag[0] ? " " : "", s_tag,
                (unsigned)s_tear.frames, s_tear.frames * 1000.0f / moved, tear_pct(s_tear.risk, s_tear.judged),
                tear_pct(s_tear.waited, s_tear.frames), tear_us_row(&s_tear), tear_rows(&s_tear));
    if (s_loads) {
        core_load_t now;
        char line[150];
        core_load_take(&now);
        if (core_load_line(line, sizeof(line), name, ms, &s_load, &now)) use_log("%s", line);
    }
}

// board.c's verdict on the frame just sent (LVGL task, display lock held), added to the running measurement
void ui_meas_tear_frame(int rows, int d_us, int risk, bool waited)
{
    if (s_name) tear_sum_add(&s_tear, rows, d_us, risk, waited);
}

// a measurement is running (an idle one doesn't count: anything may take its place)
bool ui_meas_busy(void) { return s_name != NULL && !s_idle; }

// the face's loop on home (tear meter): measured only while nothing else is, and given up to any begin
bool ui_meas_begin_idle(const char *name)
{
    if (s_name) return false;
    ui_meas_begin(name);
    s_idle = true;
    return true;
}
// what an idle one measured stopped before its loop's end (rest, a swipe): gone, no line. Never another's.
void ui_meas_drop_idle(void) { if (s_idle) { s_name = NULL; s_looks = s_idle = false; } }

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
    if (lv_event_get_target(e) != lv_event_get_current_target(e)) return;   // a page inside it (Now's) has a measurement of its own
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
