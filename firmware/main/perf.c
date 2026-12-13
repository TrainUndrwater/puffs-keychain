#include "perf.h"
#include "perf_logic.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#if CONFIG_HEAP_TASK_TRACKING
#include "esp_heap_task_info.h"
#endif

static const char *TAG = "perfm";
#define RING_BYTES (24 * 1024)
#define LINE_BYTES 3072
static char *s_ring, *s_line;   // PSRAM, taken at the first note
static size_t s_len;
static SemaphoreHandle_t s_mux;

static bool ring_ready(void)
{
    if (!s_mux) s_mux = xSemaphoreCreateMutex();
    if (!s_ring) s_ring = heap_caps_malloc(RING_BYTES, MALLOC_CAP_SPIRAM);
    if (!s_line) s_line = heap_caps_malloc(LINE_BYTES, MALLOC_CAP_SPIRAM);
    return s_mux && s_ring && s_line;
}

static void ring_add_locked(size_t n)   // s_line holds n bytes
{
    if (n + 1 > RING_BYTES) return;
    while (s_len + n + 1 > RING_BYTES) {   // drop the oldest lines
        char *nl = memchr(s_ring, '\n', s_len);
        size_t cut = nl ? (size_t)(nl - s_ring) + 1 : s_len;
        memmove(s_ring, s_ring + cut, s_len - cut);
        s_len -= cut;
    }
    memcpy(s_ring + s_len, s_line, n);
    s_len += n;
    s_ring[s_len++] = '\n';
}

void perf_note(const char *fmt, ...)
{
    if (!ring_ready()) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(s_line, LINE_BYTES, fmt, ap);
    va_end(ap);
    if (n >= LINE_BYTES) n = LINE_BYTES - 1;
    if (n > 0) {
        ring_add_locked(n);
#if CONFIG_PUFFS_PERF_SERIAL
        printf("PERF>%s\n", s_line);   // whole, for the Mac on the USB cable
#else
        ESP_LOGI(TAG, "%.*s", n > 400 ? 400 : n, s_line);
#endif
    }
    xSemaphoreGive(s_mux);
}

char *perf_take(bool clear)
{
    if (!s_mux || !s_ring) return NULL;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    char *out = s_len ? heap_caps_malloc(s_len + 1, MALLOC_CAP_SPIRAM) : NULL;
    if (out) {
        memcpy(out, s_ring, s_len);
        out[s_len] = 0;
        if (clear) s_len = 0;
    }
    xSemaphoreGive(s_mux);
    return out;
}

// ------------------------------------------------------------------ frame meter

static EXT_RAM_BSS_ATTR perf_stats_t s_st;   // PSRAM: measuring must not cost internal RAM
static lv_timer_t *s_end;
static EXT_RAM_BSS_ATTR char s_name[48];
static int s_span_ms, s_cmd_ms;
static int64_t s_flush0;

static void meter_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    switch (lv_event_get_code(e)) {
    case LV_EVENT_RENDER_START: perf_stats_render_start(&s_st, now); break;
    case LV_EVENT_RENDER_READY:
        perf_stats_render_ready(&s_st, now, (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        break;
    case LV_EVENT_FLUSH_START: s_flush0 = now; break;
    case LV_EVENT_FLUSH_FINISH: if (s_flush0) perf_stats_flush(&s_st, now - s_flush0); s_flush0 = 0; break;
    default: break;
    }
}

static void meter_end(lv_timer_t *t)
{
    lv_display_remove_event_cb_with_user_data(lv_display_get_default(), meter_cb, (void *)TAG);
    lv_timer_delete(t);
    s_end = NULL;
    static EXT_RAM_BSS_ATTR char js[512];
    perf_stats_json(&s_st, s_name, s_span_ms, s_cmd_ms, js, sizeof(js));
    perf_note("%s", js);
}

bool perf_meter_begin(const char *name, int ms)
{
    if (s_end) return false;
    lv_display_t *d = lv_display_get_default();
    if (!d) return false;
    snprintf(s_name, sizeof(s_name), "%s", name);
    for (char *c = s_name; *c; c++) if (*c == '"' || *c == '\\' || (unsigned char)*c < 32) *c = '_';
    s_span_ms = ms;
    s_cmd_ms = -1;
    s_flush0 = 0;
    perf_stats_reset(&s_st, esp_timer_get_time());
    lv_display_add_event_cb(d, meter_cb, LV_EVENT_RENDER_START, (void *)TAG);
    lv_display_add_event_cb(d, meter_cb, LV_EVENT_RENDER_READY, (void *)TAG);
    lv_display_add_event_cb(d, meter_cb, LV_EVENT_FLUSH_START, (void *)TAG);
    lv_display_add_event_cb(d, meter_cb, LV_EVENT_FLUSH_FINISH, (void *)TAG);
    s_end = lv_timer_create(meter_end, ms, NULL);
    return true;
}

void perf_meter_cmd_ms(int ms) { s_cmd_ms = ms; }

// ------------------------------------------------------------------ heap report

void perf_heap_report(const char *label)
{
    static EXT_RAM_BSS_ATTR char js[LINE_BYTES - 64];
    static SemaphoreHandle_t one;
    if (!one) one = xSemaphoreCreateMutex();
    xSemaphoreTake(one, portMAX_DELAY);
    int n = snprintf(js, sizeof(js),
        "{\"k\":\"heap\",\"label\":\"%.24s\",\"int_free\":%u,\"int_low\":%u,\"int_largest\":%u,"
        "\"ps_free\":%u,\"ps_low\":%u,\"ps_largest\":%u",
        label,
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
#if CONFIG_FREERTOS_USE_TRACE_FACILITY
    {   // every task's unused stack (bytes), to size stacks from measurement
        UBaseType_t cap = uxTaskGetNumberOfTasks() + 4;
        TaskStatus_t *ts = heap_caps_malloc(cap * sizeof(TaskStatus_t), MALLOC_CAP_SPIRAM);
        if (ts) {
            UBaseType_t got = uxTaskGetSystemState(ts, cap, NULL);
            n += snprintf(js + n, sizeof(js) - n, ",\"stack_left\":{");
            for (UBaseType_t i = 0; i < got && n < (int)sizeof(js) - 48; i++)
                n += snprintf(js + n, sizeof(js) - n, "%s\"%s#%u\":%u", i ? "," : "", ts[i].pcTaskName,
                              (unsigned)ts[i].xTaskNumber, (unsigned)ts[i].usStackHighWaterMark);
            n += snprintf(js + n, sizeof(js) - n, "}");
            heap_caps_free(ts);
        }
    }
#endif
#if CONFIG_HEAP_TASK_TRACKING
    {   // who holds the heap: bytes per task, internal and PSRAM (measure builds only)
        enum { MAXT = 48 };
        heap_task_totals_t *tot = heap_caps_calloc(MAXT, sizeof(*tot), MALLOC_CAP_SPIRAM);
        size_t nt = 0;
        if (tot) {
            heap_task_info_params_t p = { 0 };
            p.caps[0] = MALLOC_CAP_INTERNAL; p.mask[0] = MALLOC_CAP_INTERNAL;
            p.caps[1] = MALLOC_CAP_SPIRAM;   p.mask[1] = MALLOC_CAP_SPIRAM;
            p.totals = tot; p.num_totals = &nt; p.max_totals = MAXT;
            heap_caps_get_per_task_info(&p);
            n += snprintf(js + n, sizeof(js) - n, ",\"task_heap\":{");
            for (size_t i = 0; i < nt && n < (int)sizeof(js) - 64; i++) {
                const char *nm = tot[i].task ? pcTaskGetName(tot[i].task) : "(before tasks)";
                n += snprintf(js + n, sizeof(js) - n, "%s\"%s@%x\":[%u,%u]", i ? "," : "", nm ? nm : "?",
                              (unsigned)((uintptr_t)tot[i].task & 0xffff), (unsigned)tot[i].size[0], (unsigned)tot[i].size[1]);
            }
            n += snprintf(js + n, sizeof(js) - n, "}");
            heap_caps_free(tot);
        }
    }
#endif
    if (n < (int)sizeof(js) - 2) { js[n++] = '}'; js[n] = 0; }
    perf_note("%s", js);
    xSemaphoreGive(one);
}

// ------------------------------------------------------------------ byte swap cost

// The adapter swaps every flushed strip's bytes (lv_draw_sw_rgb565_swap, in the LVGL
// task). Same call, same size and kind of memory as a draw strip, timed here.
void perf_swap_bench(void)
{
    const int lines = CONFIG_PUFFS_LCD_BUF_LINES, px = 466 * lines, reps = 200;
    uint16_t *b = heap_caps_malloc(px * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    bool internal = b != NULL;
    if (!b) b = heap_caps_malloc(px * 2, MALLOC_CAP_SPIRAM);
    if (!b) { perf_note("{\"k\":\"swap\",\"error\":\"no memory\"}"); return; }
    for (int i = 0; i < px; i++) b[i] = (uint16_t)(i * 2654435761u >> 16);
    int64_t t0 = esp_timer_get_time();
    for (int r = 0; r < reps; r++) lv_draw_sw_rgb565_swap(b, px);
    int64_t us = esp_timer_get_time() - t0;
    heap_caps_free(b);
    perf_note("{\"k\":\"swap\",\"lines\":%d,\"internal\":%s,\"us_per_strip\":%.1f,\"ms_per_full_frame\":%.2f}",
              lines, internal ? "true" : "false", (double)us / reps, (double)us / reps / lines * 466 / 1000.0);
}

// ------------------------------------------------------------------ USB command channel

#if CONFIG_PUFFS_PERF_SERIAL
#include "hal/usb_serial_jtag_ll.h"
#include "mbedtls/base64.h"
#include "nav.h"
#include "sync.h"

static void shot_row(const uint8_t *px, int y, int bytes)
{
    static EXT_RAM_BSS_ATTR unsigned char b64[1400];
    size_t out = 0;
    if (mbedtls_base64_encode(b64, sizeof(b64), &out, px, bytes) == 0) printf("SHOT>%d:%.*s\n", y, (int)out, b64);
}

static void serial_cmd(const char *cmd)
{
    if (!strcmp(cmd, "shot") || !strcmp(cmd, "shotdump")) {
        int w = 0, h = 0;
        uint32_t crc = sync_screen_crc(cmd[4] ? shot_row : NULL, &w, &h);
        perf_note("{\"k\":\"shot\",\"w\":%d,\"h\":%d,\"crc\":\"%08x\"}", w, h, (unsigned)crc);
        return;
    }
    bool ok = nav_show(cmd);
    printf("PERF>{\"k\":\"ack\",\"cmd\":\"%s\",\"ok\":%s}\n", cmd, ok ? "true" : "false");
}

// The secondary console only writes; what the Mac types sits in the USB receive FIFO, read
// here a few times a second with no driver and no interrupt (nothing else reads it).
static void serial_task(void *arg)
{
    (void)arg;
    static EXT_RAM_BSS_ATTR char line[64];
    int n = 0;
    for (;;) {
        uint8_t b[32];
        int k = usb_serial_jtag_ll_rxfifo_data_available() ? (int)usb_serial_jtag_ll_read_rxfifo(b, sizeof(b)) : 0;
        if (k <= 0) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        for (int i = 0; i < k; i++) {
            char c = (char)b[i];
            if (c == '\n' || c == '\r') {
                line[n] = 0;
                if (n > 3 && !strncmp(line, "P> ", 3)) serial_cmd(line + 3);
                n = 0;
            } else if (c == '"' || c == '\\' || (unsigned char)c < 32) {
                // never echoed into JSON
            } else if (n < (int)sizeof(line) - 1) line[n++] = c;
        }
    }
}

void perf_serial_start(void)
{
    static bool on;
    if (on) return;
    on = true;
    // the screenshot renders the screen in this task (as the web server's does, in 10 KB)
    xTaskCreatePinnedToCoreWithCaps(serial_task, "perfser", 10240, NULL, 4, NULL, 1, MALLOC_CAP_SPIRAM);
    printf("PERF>{\"k\":\"ready\"}\n");
}
#else
void perf_serial_start(void) {}
#endif
