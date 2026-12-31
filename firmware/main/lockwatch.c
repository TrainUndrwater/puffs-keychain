#include "lockwatch.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "esp_task.h"
#include "lock_fair_logic.h"

static volatile TaskHandle_t s_holder;
static volatile int s_depth;
static volatile int64_t s_since;
static volatile uintptr_t s_pc;

esp_err_t __real_bsp_display_lock(uint32_t timeout_ms);
void __real_bsp_display_unlock(void);

esp_err_t __wrap_bsp_display_lock(uint32_t timeout_ms)
{
    uintptr_t pc = (uintptr_t)__builtin_return_address(0);
    // The main loop always gets its turn. The lock is a FreeRTOS mutex: released, it goes to the
    // waiting task with the highest priority. The main loop runs at priority 1 and waits with
    // the pal's frame task (4), talk (5), captions (4): while frames take about as long as the
    // pal's frame period one of those is always waiting too, and the main loop never got the
    // lock; after 20 s the freeze guard restarted the keychain (9, 11, 12 Dec and three times on
    // 13 Dec; the LVGL task was drawing all along). So the main loop waits above every other
    // user of the lock and goes back to its own priority once it has it (a priority lent to
    // it by a waiter stays until its unlock: vTaskPrioritySet only sets its own).
    static TaskHandle_t s_main;
    if (!s_main) s_main = xTaskGetHandle("main");
    bool boost = lock_fair_boost(xTaskGetCurrentTaskHandle() == s_main, xPortInIsrContext());
    if (boost) vTaskPrioritySet(NULL, LOCK_FAIR_WAIT_PRIO);
    esp_err_t e = __real_bsp_display_lock(timeout_ms);
    if (boost) vTaskPrioritySet(NULL, ESP_TASK_MAIN_PRIO);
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

int lockwatch_mine(void) { return s_holder == xTaskGetCurrentTaskHandle() ? s_depth : 0; }   // only the holder changes it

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
