#include "ui_drain.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "use_log.h"

bool ui_layer_drain(lv_layer_t *layer, const char *who)
{
    if (!layer->draw_task_head) return true;
    int64_t t0 = esp_timer_get_time();
    while (layer->draw_task_head) {   // LV_OS_NONE: each dispatch draws at once, unless a buffer can't be had
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
        if (layer->draw_task_head && esp_timer_get_time() - t0 > UI_DRAIN_MS * 1000LL) {
            static int64_t said;
            int64_t now = esp_timer_get_time();
            if (!said || now - said > 5000000) {
                said = now;
                use_log("draw: %s waited %d ms for what's under it, skipped (PSRAM free %u largest %u KB)", who,
                        (int)((now - t0) / 1000), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                        (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
            }
            return false;
        }
    }
    return true;
}
