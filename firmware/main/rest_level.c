#include "rest_level.h"
#include <stdatomic.h>
#include <stdint.h>
#include "lvgl.h"
#include "nvs.h"
#include "pwrsleep.h"
#include "rest_logic.h"
#include "use_log.h"

static atomic_int s_pct[2] = { REST_NIGHT_PCT, REST_DAY_PCT };
static const char *const KEY[2] = { "rest_night", "rest_day" };
static atomic_uint s_asked, s_queued, s_kept;   // changes so far: made, handed to LVGL's task, written

void rest_level_load(void)
{
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READONLY, &n) != ESP_OK) return;
    for (int d = 0; d < 2; d++) {
        uint8_t v;
        if (nvs_get_u8(n, KEY[d], &v) == ESP_OK && rest_pct_ok(v)) s_pct[d] = v;
    }
    nvs_close(n);
}
int rest_level_pct(bool day) { return s_pct[day]; }
bool rest_level_cmd(const char *what)
{
    bool day;
    int pct;
    if (!rest_cmd_read(what, &day, &pct)) return false;
    const int was = atomic_exchange(&s_pct[day], pct);
    if (was == pct) return true;
    use_log("sleeping brightness by %s: %d%%, was %d%%", day ? "day" : "night", pct, was);
    s_asked++;
    pwrsleep_light_poke();   // the main loop shows it and has it kept
    return true;
}
bool rest_level_saving(void) { return s_kept != s_asked; }
static void save(void *arg)   // LVGL's own task (an internal stack), as the slider's
{
    (void)arg;
    const unsigned upto = s_asked;
    nvs_handle_t n;
    esp_err_t e = nvs_open("puffs", NVS_READWRITE, &n);
    if (e == ESP_OK) {
        for (int d = 0; d < 2 && e == ESP_OK; d++) e = nvs_set_u8(n, KEY[d], (uint8_t)s_pct[d]);
        if (e == ESP_OK) e = nvs_commit(n);
        nvs_close(n);
    }
    if (e != ESP_OK) use_log("sleeping brightness: not kept (%d), gone at a restart", (int)e);
    s_kept = upto;
}
void rest_level_save(void)
{
    const unsigned upto = s_asked;
    if (s_kept == upto || s_queued == upto) return;
    if (lv_async_call(save, NULL) == LV_RESULT_OK) s_queued = upto;   // (no room: the next pass)
}
