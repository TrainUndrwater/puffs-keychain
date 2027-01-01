#include "again.h"
#include "again_logic.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sync.h"
#include "use_log.h"

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

bool again_due(bool post, const char *path, int64_t began, bool left, int status, bool (*newer)(void))
{
    const again_t k = again_kind(post, path, NULL);
    if (!again_may(k, left, status, true)) return false;   // (most of them: no wait at all)
    const int64_t failed = now_ms();
    vTaskDelay(pdMS_TO_TICKS(50));                         // (the socket may hear of a loss just before sync.c does)
    const int64_t lost = sync_lost_at();
    if (!lost || lost < began - AGAIN_MS || (lost < began && sync_connected())) return false;   // Wi-Fi was fine: the Mac didn't answer
    while (sync_enabled() && !newer() && now_ms() - failed < AGAIN_MS) {   // (a newer volume or press goes first: this one is out of date)
        if (sync_connected() && !sync_moving()) return true;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    const char *name = "?";
    again_kind(post, path, &name);
    use_log("again: %s: %s %d ms, not sent again", name, newer() ? "a newer tap after" : "Wi-Fi not back in", (int)(now_ms() - failed));
    return false;
}

void again_said(bool post, const char *path, int64_t began, bool left, bool ok)
{
    const char *name = "?";
    again_kind(post, path, &name);
    use_log("again: %s: %s in a Wi-Fi drop, sent once more, %s %d ms after the first", name, left ? "no answer" : "not sent", ok ? "done" : "failed",
            (int)(now_ms() - began));
}
