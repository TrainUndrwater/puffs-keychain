#include "call_mem.h"
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "use_log.h"

#if CONFIG_HEAP_USE_HOOKS
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_on;                                  // off, a hook is one compare
static EXT_RAM_BSS_ATTR call_mem_t s_now[CALL_MEM_N], s_top[CALL_MEM_N];
static unsigned s_sum, s_most;
static int s_missed;                                        // no place left for one
static int64_t s_t0, s_most_at;

void IRAM_ATTR esp_heap_trace_alloc_hook(void *ptr, size_t size, uint32_t caps)
{
    (void)caps;
    if (!s_on || size < CALL_MEM_MIN || !ptr || !esp_ptr_internal(ptr) || xPortInIsrContext()) return;
    const char *who = xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED ? "?" : pcTaskGetName(NULL);
    portENTER_CRITICAL(&s_mux);
    int at = -1;
    for (int i = 0; i < CALL_MEM_N; i++) {
        if (s_now[i].p == ptr) { s_sum -= s_now[i].size; at = i; break; }   // (grown where it was)
        if (at < 0 && !s_now[i].p) at = i;
    }
    if (at < 0) s_missed++;
    else {
        s_now[at].p = ptr;
        s_now[at].size = size;
        strlcpy(s_now[at].who, who, sizeof(s_now[at].who));
        s_sum += size;
        if (s_sum > s_most) { s_most = s_sum; s_most_at = esp_timer_get_time(); memcpy(s_top, s_now, sizeof(s_top)); }
    }
    portEXIT_CRITICAL(&s_mux);
}
void IRAM_ATTR esp_heap_trace_free_hook(void *ptr)
{
    if (!s_on || !ptr || !esp_ptr_internal(ptr) || xPortInIsrContext()) return;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < CALL_MEM_N; i++) if (s_now[i].p == ptr) { s_sum -= s_now[i].size; s_now[i].p = NULL; break; }
    portEXIT_CRITICAL(&s_mux);
}
void call_mem_begin(void)
{
    s_on = false;
    portENTER_CRITICAL(&s_mux);
    memset(s_now, 0, sizeof(s_now));
    memset(s_top, 0, sizeof(s_top));
    s_sum = s_most = 0;
    s_missed = 0;
    s_t0 = s_most_at = esp_timer_get_time();
    portEXIT_CRITICAL(&s_mux);
    s_on = true;
}
void call_mem_end(const char *what)
{
    if (!s_on) return;
    s_on = false;
    char line[96];
    call_mem_line(s_top, CALL_MEM_N, line, sizeof(line));
    use_log_keep("%s: internal RAM taken since it began, most %u KB at %d ms, %d not noted", what, s_most / 1024, (int)((s_most_at - s_t0) / 1000), s_missed);
    use_log_keep("%s: held then: %s", what, line);
}
#else
void call_mem_begin(void) {}
void call_mem_end(const char *what) { (void)what; }
#endif
