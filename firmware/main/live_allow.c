#include "live_allow.h"
#include <stdatomic.h>
#include <stdint.h>
#include "esp_timer.h"
#include "nvs.h"
#include "use_log.h"

#define KEY      "live_allow"
#define VIDEO    1
#define ALERTS   2
#define AGAIN_US (60 * 1000000LL)              // flash didn't take it: not every pass

static atomic_int s_now;                       // the bits
static int s_kept;                             // ...in flash (the main task's)
static int64_t s_again_at;

void live_allow_load(void)
{
    nvs_handle_t n;
    uint8_t v;
    if (nvs_open("puffs", NVS_READONLY, &n) != ESP_OK) return;
    if (nvs_get_u8(n, KEY, &v) == ESP_OK && v <= (VIDEO | ALERTS)) s_now = s_kept = v;
    nvs_close(n);
}
void live_allow_said(int video, int alerts)
{
    int v = s_now;
    if (video >= 0) v = video ? v | VIDEO : v & ~VIDEO;
    if (alerts >= 0) v = alerts ? v | ALERTS : v & ~ALERTS;
    s_now = v;
}
bool live_allow_video(void) { return s_now & VIDEO; }
bool live_allow_alerts(void) { return s_now & ALERTS; }
bool live_allow_saving(void) { return s_now != s_kept && esp_timer_get_time() >= s_again_at; }
void live_allow_save(void)
{
    const int v = s_now;
    nvs_handle_t n;
    esp_err_t e = nvs_open("puffs", NVS_READWRITE, &n);
    if (e == ESP_OK) {
        e = nvs_set_u8(n, KEY, (uint8_t)v);
        if (e == ESP_OK) e = nvs_commit(n);
        nvs_close(n);
    }
    if (e == ESP_OK) s_kept = v;
    else s_again_at = esp_timer_get_time() + AGAIN_US;
    use_log("talks about a video %s, about an alert %s: %s", v & VIDEO ? "yes" : "no", v & ALERTS ? "yes" : "no", e == ESP_OK ? "kept" : "not kept, tried again");
}
