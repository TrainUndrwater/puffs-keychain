// LVGL's draw threads, made here instead of by LVGL (the linker wraps lv_thread_init,
// main/CMakeLists.txt). Two of them since 16 Dec, one per core (owner: "begin work on using
// both cores"); LVGL's own xTaskCreate puts each 6 KB stack in internal RAM, which Wi-Fi
// needs (its low point was 11 KB with one). Their stacks go to PSRAM instead: a draw thread
// never writes flash, so a PSRAM stack is allowed (SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY).
// No core pinning: FreeRTOS runs each on whichever core is free.
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "lvgl.h"
#include "src/osal/lv_os_private.h"

lv_result_t __real_lv_thread_init(lv_thread_t *t, const char *const name, lv_thread_prio_t prio,
                                  void (*fn)(void *), size_t stack, void *arg);

static void run(void *arg)
{
    lv_thread_t *t = arg;
    t->pvStartRoutine(t->pTaskArg);
    vTaskDeleteWithCaps(NULL);
}

lv_result_t __wrap_lv_thread_init(lv_thread_t *t, const char *const name, lv_thread_prio_t prio,
                                  void (*fn)(void *), size_t stack, void *arg)
{
    t->pTaskArg = arg;
    t->pvStartRoutine = fn;
    if (xTaskCreatePinnedToCoreWithCaps(run, name, (uint32_t)stack, t, tskIDLE_PRIORITY + prio, &t->xTaskHandle,
                                        tskNO_AFFINITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS)
        return LV_RESULT_OK;
    // no PSRAM for it: LVGL's own way, internal RAM
    return __real_lv_thread_init(t, name, prio, fn, stack, arg);
}
