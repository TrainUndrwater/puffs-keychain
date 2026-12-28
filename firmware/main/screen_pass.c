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
#include "owner_guard.h"
#include "app.h"
#include "esp_timer.h"
#include "ui_fps.h"
#include "ui_meas.h"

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
    { "m1500:stroke 233 460 233 120 260", 2200 },               // (was the edge close: now a Settings scroll)
    { "m1500:haptics", 2000 },
    { "m1500:stroke 110 380 110 100 300", 2000 },               // Haptics scroll
    { "m1500:home", 2000 },
    { "m1500:stroke 233 8 233 420 320", 2200 },                 // Alerts pull
    { "m1500:stroke 110 300 110 120 260", 2000 },               // Alerts scroll
    { "m1500:stroke 233 460 233 60 260", 2200 },                // Alerts close
    { "m1500:chat", 2200 },                                     // Messages (open: split too)
    { "m1500:stroke 110 140 110 390 300", 2000 },               // Messages scroll
    { "m1500:stroke 110 40 110 430 300", 2200 },                // Messages close: a pull from the top band (split)
    // Messages scroll with each part off in turn (20 Dec): what a scroll frame spends its time on; all back after
    { "m1500:chat", 2200 },
    { "m1500:stroke 110 390 110 140 300", 2000 },               // down: the baseline this time
    { "chatexp 1", 300 },  { "m1500:stroke 110 140 110 390 300", 2000 },   // no text
    { "chatexp 2", 300 },  { "m1500:stroke 110 390 110 140 300", 2000 },   // no bubble fills
    { "chatexp 4", 300 },  { "m1500:stroke 110 140 110 390 300", 2000 },   // no backdrop
    { "chatexp 8", 300 },  { "m1500:stroke 110 390 110 140 300", 2000 },   // no tails
    { "chatexp 15", 300 }, { "m1500:stroke 110 140 110 390 300", 2000 },   // nothing but the list
    { "chatexp 0", 300 },
    // the curved bar's cost (22 Dec): the same scrolls with it off, then on, on one build
    { "arcbar 0", 300 },
    { "m1500:stroke 110 140 110 390 300", 2000 }, { "m1500:stroke 110 390 110 140 300", 2000 },   // Messages, off
    { "arcbar 1", 300 },
    { "m1500:stroke 110 140 110 390 300", 2000 }, { "m1500:stroke 110 390 110 140 300", 2000 },   // Messages, on
    { "m1500:home", 2000 },
    { "m1500:settings", 2000 },
    { "arcbar 0", 300 },
    { "m1500:stroke 110 380 110 100 300", 2000 }, { "m1500:stroke 110 100 110 380 300", 2000 },   // Settings, off
    { "arcbar 1", 300 },
    { "m1500:stroke 110 380 110 100 300", 2000 }, { "m1500:stroke 110 100 110 380 300", 2000 },   // Settings, on
    { "m1500:home", 2000 },
    { "m1500:stroke 233 8 233 420 320", 2200 },                 // Alerts open
    { "arcbar 0", 300 },
    { "m1500:stroke 110 300 110 120 260", 2000 }, { "m1500:stroke 110 120 110 300 260", 2000 },   // Alerts, off
    { "arcbar 1", 300 },
    { "m1500:stroke 110 300 110 120 260", 2000 }, { "m1500:stroke 110 120 110 300 260", 2000 },   // Alerts, on
    { "m1500:stroke 233 460 233 60 260", 2200 },                // Alerts close
    { "m1500:home", 2000 },
    // the Nest player (19 Dec 5:06 and 5:17 PM: two crashes when it swapped screens): from home, then over the
    // settled Alerts list; a panel opening sends it away (cam_alert.c leave), then home. Silent; marks nothing.
    { "m3000:camplayer", 9000 },
    { "m1500:stroke 233 460 233 60 260", 2200 },                // the player closed, as a swipe does
    { "m1500:apps", 2500 },
    { "m1500:home", 2000 },
    { "m1500:stroke 233 8 233 420 320", 2500 },                 // Alerts open, settled
    { "m3000:camplayer", 9000 },
    { "m1500:stroke 233 460 233 60 260", 2200 },                // the player closed, as a swipe does
    { "m1500:apps", 2500 },
    { "m1500:home", 2000 },
    // the drawer wiggling (22 Dec 6:50 PM): its frames for 3 s, no touch (a stroke would move the owner's icons), Done
    { "m1500:apps", 2500 },
    { "drawedit 1", 3000 },
    { "drawedit 0", 800 },
    { "m1500:home", 2000 },
    // the Gallery (22 Dec): open, the grid scrolled down and back (thumbnails load as rows come in), home
    { "m1500:apps", 2500 },
    { "m1500:gallery", 2500 },
    { "m1500:stroke 110 380 110 100 300", 2000 }, { "m1500:stroke 110 100 110 380 300", 2000 },
    { "gallery open", 5000 }, { "gallery close", 800 },   // long enough to see it play             // the grow to full screen
    { "m1500:home", 2000 },
    // the Faces picker's glides (27 Dec): two sizes a face (the build's), then the old four on the same build; a
    // "pass: picker N sizes" line goes before each run. Glides only: never palpick (that would change the face)
    { "palsizes 2", 300 },
    { "m1500:pals", 3000 },                                     // open; the faces made meanwhile
    { "m1500:palnext", 2000 }, { "m1500:palnext", 2000 }, { "m1500:palnext", 2000 }, { "m1500:palprev", 2000 },
    { "m1500:home", 2000 },
    { "palsizes 4", 300 },
    { "m1500:pals", 3000 },
    { "m1500:palnext", 2000 }, { "m1500:palnext", 2000 }, { "m1500:palnext", 2000 }, { "m1500:palprev", 2000 },
    { "m1500:home", 2000 },
    { "palsizes 2", 300 },                                      // and st_task puts it back too, however the pass ends
    { "home", 500 },
};

static volatile bool s_armed, s_running;
static int64_t s_armed_at;   // ms; a pass not started 10 min after arming is dropped (26 Dec)
static volatile int s_rounds = 1;   // a soak (owner 19 Dec 4:53 PM): the same steps, round after round
bool screen_pass_running(void) { return s_running; }
void screen_pass_arm(void) { if (!s_running) { s_armed = true; s_armed_at = esp_timer_get_time() / 1000; } }
void screen_pass_set_rounds(int n) { if (!s_running) s_rounds = n < 1 ? 1 : n > SCREEN_PASS_MAX_ROUNDS ? SCREEN_PASS_MAX_ROUNDS : n; }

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
    bool aborted = false, night = false;
    int rounds = s_rounds, r = 0;
    s_rounds = 1;
    for (r = 0; r < rounds && !aborted && !night; r++) {
    if (rounds > 1) use_log("st round %d of %d", r + 1, rounds);
    for (size_t i = 0; i < sizeof(STEPS) / sizeof(STEPS[0]) && !aborted; i++) {
        // each stroke's render split too (20 Dec: draw vs the panel's SPI wait, per scroll): a "<cmd>: N fps ...
        // render R ms: draw D, flush wait W" line. A measure the step starts itself (the Alerts pull) takes over.
        // and Messages' open (20 Dec: real use opened at 18-23 fps, closed at 38-39)
        bool split = strstr(STEPS[i].cmd, "stroke ") != NULL || !strcmp(STEPS[i].cmd, "m1500:chat");
        if (split) { bsp_display_lock(-1); ui_meas_begin(STEPS[i].cmd); bsp_display_unlock(); }
        if (owner_guard_refuse(STEPS[i].cmd)) { aborted = true; break; }   // a button, a call, the dock: not only a touch
        if (!nav_show(STEPS[i].cmd)) use_log("st %.40s: refused", STEPS[i].cmd);
        // a real finger stops it at once (coordinator, 19 Dec 4:18 PM: never fight the person holding it)
        for (int w = 0; w < STEPS[i].wait && !aborted; w += 100) {
            vTaskDelay(pdMS_TO_TICKS(100));
            aborted = touched_since(t0) || owner_guard_refuse(STEPS[i].cmd);
        }
        if (split) { bsp_display_lock(-1); ui_meas_end(STEPS[i].cmd); bsp_display_unlock(); }
        unsigned il = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024;
        unsigned pl = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024;
        if (il < ilow) ilow = il;
        if (pl < plow) plow = pl;
    }
    if (rounds > 1 && !aborted)
        use_log("st round %d done: internal low %u KB, internal block min %u KB, PSRAM block min %u KB", r + 1,
                (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024), ilow, plow);
    night = cam_quiet_now();   // a soak never runs into the quiet hours
    }
    if (rounds > 1 && !aborted) use_log("st soak: %d of %d rounds%s", r, rounds, night ? " (stopped: quiet hours)" : "");
    // aborted: nothing more is shown, not even home
    if (!aborted) nav_show("chatexp 0");   // Messages whole again
    nav_show("palsizes 2");   // the picker's two sizes again, even after a stop (a flag only: shows nothing)
    if (aborted) {
        use_log("st aborted: the owner");
        // cancelled for good (26 Dec): never re-armed by itself, so it can't start hours later in the owner's hand
    } else
        use_log("st end: internal low %u KB, internal block min %u KB, PSRAM block min %u KB",
                (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024), ilow, plow);
    s_running = false;
    vTaskDeleteWithCaps(NULL);   // (vTaskDelete never gives a WithCaps task back)
}

// 0: may start; -1: off the charger; -2: armed more than 10 minutes ago (both drop it)
int screen_pass_may_start(int64_t armed_ms, bool on_battery)
{
    if (on_battery) return -1;
    if (armed_ms > 10 * 60 * 1000) return -2;
    return 0;
}

void screen_pass_poll(void)
{
    if (!s_armed || s_running) return;
    int verdict = screen_pass_may_start(esp_timer_get_time() / 1000 - s_armed_at, app_on_battery());
    if (verdict < 0) { s_armed = false; use_log("st dropped: %s", verdict == -1 ? "off the charger" : "not started within 10 min"); return; }
    bsp_display_lock(-1);
    uint32_t idle = lv_display_get_inactive_time(NULL);
    bsp_display_unlock();
    if (idle < 120000) return;                                   // someone used it in the last 2 minutes: later
    if (time(NULL) < 1700000000 || cam_quiet_now()) return;      // never at night (or with no clock)
    s_armed = false;
    s_running = true;
    if (xTaskCreatePinnedToCoreWithCaps(st_task, "screen_pass", 12 * 1024, NULL, 2, NULL, 1, MALLOC_CAP_SPIRAM) != pdPASS)
        s_running = false;
}
