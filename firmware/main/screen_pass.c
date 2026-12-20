#include "screen_pass.h"
#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "bsp/esp-bsp.h"
#include "nav.h"
#include "cam_alert.h"
#include "use_log.h"
#include "ui_fps.h"

// what the pass does, in order, and how long to leave each step (ms). "m<ms>:<cmd>" meters every frame.
// Drags keep to the left (x 110): row labels, never a switch or slider (perf strokes avoid controls).
static const struct { const char *cmd; int wait; } STEPS[] = {
    { "awake", 400 },
    { "home", 1200 },
    { "m2000:wait", 2600 },                                    // home, still
    { "m1500:apps", 2000 },                                     // drawer opens
    { "m1500:stroke 110 380 110 120 300", 2000 },               // drawer scroll
    { "m1500:home", 2000 },
    { "m1500:settings", 2000 },
    { "m1500:stroke 110 380 110 100 300", 2000 },               // Settings scroll
    { "m1500:stroke 233 460 233 120 260", 2200 },               // edge close
    { "m1500:haptics", 2000 },
    { "m1500:stroke 110 380 110 100 300", 2000 },               // Haptics scroll
    { "m1500:home", 2000 },
    { "m1500:stroke 233 8 233 420 320", 2200 },                 // Alerts pull
    { "m1500:stroke 110 300 110 120 260", 2000 },               // Alerts scroll
    { "m1500:stroke 233 460 233 60 260", 2200 },                // Alerts close
    { "m1500:chat", 2200 },                                     // Messages
    { "m1500:stroke 110 140 110 390 300", 2000 },               // Messages scroll
    { "m1500:home", 2000 },
    { "home", 500 },
};

static volatile bool s_armed, s_running;
bool screen_pass_running(void) { return s_running; }
void screen_pass_arm(void) { if (!s_running) s_armed = true; }

static bool touched_since(int64_t t0) { return ui_fps_real_press_at() > t0; }

static void st_task(void *arg)
{
    (void)arg;
    bsp_display_lock(-1);
    ui_fps_watch_real();
    bsp_display_unlock();
    int64_t t0 = esp_timer_get_time();
    use_log("st begin");
    unsigned ilow = UINT32_MAX, plow = UINT32_MAX;
    bool aborted = false;
    for (size_t i = 0; i < sizeof(STEPS) / sizeof(STEPS[0]) && !aborted; i++) {
        if (!nav_show(STEPS[i].cmd)) use_log("st %.40s: refused", STEPS[i].cmd);
        // a real finger stops it at once (coordinator, 19 Dec 4:18 PM: never fight the person holding it)
        for (int w = 0; w < STEPS[i].wait && !aborted; w += 100) {
            vTaskDelay(pdMS_TO_TICKS(100));
            aborted = touched_since(t0);
        }
        unsigned il = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024;
        unsigned pl = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024;
        if (il < ilow) ilow = il;
        if (pl < plow) plow = pl;
    }
    if (aborted) {
        nav_show("home");
        use_log("st aborted by touch");
        s_armed = true;   // again the next time it's left alone
    } else
        use_log("st end: internal low %u KB, internal block min %u KB, PSRAM block min %u KB",
                (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024), ilow, plow);
    s_running = false;
    vTaskDelete(NULL);
}

void screen_pass_poll(void)
{
    if (!s_armed || s_running) return;
    bsp_display_lock(-1);
    uint32_t idle = lv_display_get_inactive_time(NULL);
    bsp_display_unlock();
    if (idle < 120000) return;                                   // someone used it in the last 2 minutes: later
    if (time(NULL) < 1700000000 || cam_quiet_now()) return;      // never at night (or with no clock)
    s_armed = false;
    s_running = true;
    if (xTaskCreatePinnedToCoreWithCaps(st_task, "screen_pass", 4096, NULL, 2, NULL, 1, MALLOC_CAP_SPIRAM) != pdPASS)
        s_running = false;
}
