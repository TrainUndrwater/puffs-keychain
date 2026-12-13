#include "lockwatch.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_timer.h"

static volatile TaskHandle_t s_holder;
static volatile int s_depth;
static volatile int64_t s_since;
static volatile uintptr_t s_pc;

esp_err_t __real_bsp_display_lock(uint32_t timeout_ms);
void __real_bsp_display_unlock(void);

esp_err_t __wrap_bsp_display_lock(uint32_t timeout_ms)
{
    uintptr_t pc = (uintptr_t)__builtin_return_address(0);
    esp_err_t e = __real_bsp_display_lock(timeout_ms);
    // recursive: only the holder gets here while it is held, so the count is its own
    if (e == ESP_OK && s_depth++ == 0) {
        s_holder = xTaskGetCurrentTaskHandle();
        s_since = esp_timer_get_time();
        s_pc = pc;
    }
    return e;
}

void __wrap_bsp_display_unlock(void)
{
    if (s_depth > 0 && --s_depth == 0) s_holder = NULL;
    __real_bsp_display_unlock();
}

void lockwatch_get(char *name, size_t n, uint32_t *held_ms, uintptr_t *pc)
{
    TaskHandle_t h = s_holder;
    if (name && n) {
        name[0] = 0;
        if (h) strlcpy(name, pcTaskGetName(h), n);
    }
    if (held_ms) *held_ms = h ? (uint32_t)((esp_timer_get_time() - s_since) / 1000) : 0;
    if (pc) *pc = h ? s_pc : 0;
}

void lockwatch_describe(char *buf, size_t n)
{
    char name[16];
    uint32_t ms;
    uintptr_t pc;
    lockwatch_get(name, sizeof(name), &ms, &pc);
    if (name[0]) snprintf(buf, n, "'%s' for %u ms, taken at 0x%08x", name, (unsigned)ms, (unsigned)pc);
    else snprintf(buf, n, "no app task (LVGL's own task)");
}
