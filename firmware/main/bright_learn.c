#include "bright_learn.h"
#include <time.h>
#include "lvgl.h"
#include "nvs.h"
#include "use_log.h"
#include "ui_fps.h"   // ui_fps_real_press_at
#include "esp_timer.h"

static bright_learn_t s_bl;
static bool s_read;
static uint8_t s_pct;      // the level to keep with it
static bool s_dirty;

static bool clock_now(int64_t *now, int *min)
{
    const time_t t = time(NULL);
    if (t < 1700000000) return false;   // no clock yet: nothing learned, nothing changed
    struct tm tm;
    localtime_r(&t, &tm);
    *now = t;
    *min = tm.tm_hour * 60 + tm.tm_min;
    return true;
}
static void read_once(void)
{
    if (s_read) return;
    s_read = true;
    nvs_handle_t n;
    size_t len = sizeof(s_bl);
    bool ok = false;
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) {
        ok = nvs_get_blob(n, "bright_day", &s_bl, &len) == ESP_OK && len == sizeof(s_bl) && bl_ok(&s_bl);
        nvs_close(n);
    }
    if (!ok) memset(&s_bl, 0, sizeof(s_bl));
}
static void save(void *arg)   // LVGL's own task, as the slider's own save: the main loop's stack is short
{
    (void)arg;
    if (!s_dirty) return;
    s_dirty = false;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) != ESP_OK) return;
    nvs_set_blob(n, "bright_day", &s_bl, sizeof(s_bl));
    nvs_set_u8(n, "bright", s_pct);
    nvs_commit(n);
    nvs_close(n);
}
static bool by_remote(void)   // a test's finger, not a person's: never learned
{
    const int64_t t = use_log_test_ms();
    return t && esp_timer_get_time() / 1000 - t < USE_LOG_TEST_MS && ui_fps_real_press_at() / 1000 < t;
}
void bright_learn_touch(int pct)
{
    int64_t now;
    int min;
    if (by_remote() || !clock_now(&now, &min)) return;
    read_once();
    bl_touch(&s_bl, now, min, pct);
    s_pct = pct;
    s_dirty = true;   // (the slider saved the level itself; the day is written as the screen rests)
    int gap;
    use_log("brightness learned: %d%% from about %02d:%02d on (set %d%%)", bl_prev(&s_bl, min / BL_STEP_MIN, &gap), min / 60, min % 60, pct);
}
int bright_learn_wake(int pct)
{
    int64_t now;
    int min;
    if (!clock_now(&now, &min)) return pct;
    read_once();
    const bool held = s_bl.held;
    const int v = bl_wake(&s_bl, now, min);
    if (held != s_bl.held) s_dirty = true;
    if (!v || v == pct) return pct;
    s_dirty = true;   // written as it rests, never in the wake
    use_log("brightness %d%% by itself (was %d%%)", v, pct);
    return v;
}
void bright_learn_rest(int pct, bool used)
{
    int64_t now;
    int min;
    if (!clock_now(&now, &min)) return;
    read_once();
    s_pct = pct;
    if (used && !by_remote() && s_bl.level == pct && bl_good(&s_bl, now, min / BL_STEP_MIN, true)) s_dirty = true;
    if (s_dirty) lv_async_call(save, NULL);
}
