#include "core_load.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

void core_load_take(core_load_t *l)
{
    memset(l, 0, sizeof(*l));
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS && CONFIG_FREERTOS_USE_TRACE_FACILITY
    static const char *const task[CORE_LOAD_N] = { "lvgl", "swdraw", "capture", "livemic", "livertc", "livespk", "tiT", "wifi", "sprites" };
    for (int i = 0; i < CORE_LOAD_N; i++) {
        TaskHandle_t t = xTaskGetHandle(task[i]);
        TaskStatus_t s;
        if (!t) continue;
        vTaskGetInfo(t, &s, pdFALSE, eReady);   // (no stack scan, no state looked up: only its counter is wanted)
        l->us[i] = (uint32_t)s.ulRunTimeCounter;
    }
    for (int c = 0; c < 2; c++) l->idle[c] = (uint32_t)ulTaskGetIdleRunTimeCounterForCore(c);
#endif
}
