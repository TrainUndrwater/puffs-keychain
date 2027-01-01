#include "perf.h"
#include "music.h"
#include "perf_logic.h"
#include "use_log.h"
#include "screen_pass.h"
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
#include "bsp/esp-bsp.h"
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
    // the camera player's lines also go to battery.log (no serial in real use; 19 Dec): copied out under the lock
    char keep[200];
    bool to_log = n > 0 && perf_line_to_batlog(s_line);
    if (to_log) snprintf(keep, sizeof(keep), "%s", s_line);
    // the screen pass's meter lines, made short (screen_pass.c)
    char st[112];
    bool st_log = !to_log && n > 0 && screen_pass_running() && perf_meter_compact(s_line, st, sizeof(st));
    xSemaphoreGive(s_mux);
    if (to_log) use_log("perf %s", keep);
    if (st_log) use_log("%s", st);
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
#include "test.h"
#include "mbedtls/base64.h"
#include "nav.h"
#include "first_room.h"
#include "sync.h"

static void shot_row(const uint8_t *px, int y, int bytes)
{
    static EXT_RAM_BSS_ATTR unsigned char b64[1400];
    size_t out = 0;
    if (mbedtls_base64_encode(b64, sizeof(b64), &out, px, bytes) == 0) printf("SHOT>%d:%.*s\n", y, (int)out, b64);
    if ((y & 15) == 15) vTaskDelay(1);   // a whole picture is seconds of printing: let core 1's idle task run
}

// A sampling profile of the LVGL task (measurement builds): every 500 us, if the task was
// running (preempted by this timer, both on core 0), count the address it was stopped at
// and the address it would return to. "prof 1" starts, "prof 0" stops and prints the counts
// as PROF> lines; tools resolve the addresses against the build's ELF.
#define PROF_N 2048
typedef struct { uint32_t a, n; } prof_t;
static prof_t *s_prof[2];
static esp_timer_handle_t s_prof_t;
static TaskHandle_t s_prof_task;
static uint32_t s_prof_run, s_prof_all;
static void prof_add(prof_t *t, uint32_t a)
{
    for (uint32_t i = (a * 2654435761u) >> 21, k = 0; k < 64; k++, i = (i + 1) & (PROF_N - 1)) {
        if (t[i].a == a || !t[i].n) { t[i].a = a; t[i].n++; return; }
    }
}
// Since LV_OS_FREERTOS (54b15d6) the pixels are painted by LVGL's draw thread ("swdraw"), not
// the lvgl task, and it may run on either core: it is sampled too, from the timer on core 0
// and from a sampler task on core 1 (16 Dec), so a profile covers painting as well as bookkeeping.
static TaskHandle_t s_prof_draw, s_prof_sampler;
static volatile bool s_prof_on;
static uint32_t s_prof_draw_n;
static void prof_sample(TaskHandle_t t, bool draw)
{
    if (!t || eTaskGetState(t) != eReady) return;
    const uint32_t *sp = *(const uint32_t **)t;   // pxTopOfStack: the saved frame (exit, pc, ps, a0, ...)
    s_prof_run++;
    if (draw) s_prof_draw_n++;
    prof_add(s_prof[0], sp[1] & ~7u);
    prof_add(s_prof[1], ((sp[3] & 0x3fffffffu) | 0x40000000u) & ~7u);
}
static portMUX_TYPE s_prof_mux = portMUX_INITIALIZER_UNLOCKED;
static void prof_tick(void *arg)
{
    (void)arg;
    taskENTER_CRITICAL(&s_prof_mux);
    s_prof_all++;
    prof_sample(s_prof_task, false);
    prof_sample(s_prof_draw, true);
    taskEXIT_CRITICAL(&s_prof_mux);
}
static void prof_sampler(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(1);
        if (!s_prof_on) continue;
        taskENTER_CRITICAL(&s_prof_mux);
        prof_sample(s_prof_draw, true);
        taskEXIT_CRITICAL(&s_prof_mux);
    }
}
// How often a layout pass is asked for and by whom (the linker wraps lv_obj_update_layout in
// measurement builds), how often the screen really was dirty, and how many objects it walks.
#include "src/core/lv_obj_private.h"
void __real_lv_obj_update_layout(const lv_obj_t *obj);
static prof_t s_lay[64];
static uint32_t s_lay_calls, s_lay_dirty;
static int64_t s_lay_us;
void __wrap_lv_obj_update_layout(const lv_obj_t *obj)
{
    uint32_t a = ((uint32_t)__builtin_return_address(0) & 0x3fffffffu) | 0x40000000u;
    lv_obj_t *scr = lv_obj_get_screen(obj);
    bool dirty = scr && scr->scr_layout_inv;
    s_lay_calls++;
    if (dirty) {
        s_lay_dirty++;
        for (int i = 0; i < 64; i++) if (s_lay[i].a == a || !s_lay[i].n) { s_lay[i].a = a; s_lay[i].n++; break; }
    }
    int64_t t = esp_timer_get_time();
    __real_lv_obj_update_layout(obj);
    if (dirty) s_lay_us += esp_timer_get_time() - t;
}
static uint32_t obj_count(lv_obj_t *o)
{
    uint32_t n = 1, k = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < k; i++) n += obj_count(lv_obj_get_child(o, i));
    return n;
}

// CPU time per task over a profile (FreeRTOS run-time stats): tells a draw thread that waits
// for a core (little run time) from one busy in critical sections (much), 16 Dec
#define PROF_TASKS 48
static TaskStatus_t *s_rt0;
static UBaseType_t s_rt0_n;
static uint32_t s_rt0_total;
static void prof_runtime(bool start)
{
    TaskStatus_t *ts = heap_caps_malloc(PROF_TASKS * sizeof(TaskStatus_t), MALLOC_CAP_SPIRAM);
    if (!ts) return;
    configRUN_TIME_COUNTER_TYPE total = 0;
    UBaseType_t n = uxTaskGetSystemState(ts, PROF_TASKS, &total);
    if (start) {
        heap_caps_free(s_rt0);
        s_rt0 = ts; s_rt0_n = n; s_rt0_total = (uint32_t)total;
        return;
    }
    for (UBaseType_t i = 0; i < n; i++) {
        uint32_t before = 0;
        for (UBaseType_t j = 0; s_rt0 && j < s_rt0_n; j++)
            if (s_rt0[j].xHandle == ts[i].xHandle) { before = (uint32_t)s_rt0[j].ulRunTimeCounter; break; }
        uint32_t us = (uint32_t)ts[i].ulRunTimeCounter - before;
        if (us >= 5000) printf("PROF>task %s prio %u: %u ms\n", ts[i].pcTaskName,
                               (unsigned)ts[i].uxCurrentPriority, (unsigned)(us / 1000));
    }
    printf("PROF>task wall %u ms\n", (unsigned)(((uint32_t)total - s_rt0_total) / 1000));
    heap_caps_free(ts);
}

static void prof_cmd(bool on)
{
    if (!s_prof[0]) {
        s_prof[0] = heap_caps_calloc(2 * PROF_N, sizeof(prof_t), MALLOC_CAP_SPIRAM);
        s_prof_task = xTaskGetHandle("lvgl");
        s_prof_draw = xTaskGetHandle("swdraw");
        xTaskCreatePinnedToCore(prof_sampler, "prof1", 2048, NULL, configMAX_PRIORITIES - 2, &s_prof_sampler, 1);
        const esp_timer_create_args_t a = { .callback = prof_tick, .name = "prof" };
        if (!s_prof[0] || !s_prof_task || esp_timer_create(&a, &s_prof_t) != ESP_OK) { printf("PROF>failed\n"); return; }
        s_prof[1] = s_prof[0] + PROF_N;
    }
    esp_timer_stop(s_prof_t);
    s_prof_on = on;
    if (on) {
        s_prof_draw_n = 0;
        prof_runtime(true);
        memset(s_prof[0], 0, 2 * PROF_N * sizeof(prof_t));
        s_prof_run = s_prof_all = 0;
        memset(s_lay, 0, sizeof(s_lay));
        s_lay_calls = s_lay_dirty = 0;
        s_lay_us = 0;
        esp_timer_start_periodic(s_prof_t, 500);
        return;
    }
    prof_runtime(false);
    printf("PROF>total %u %u\n", (unsigned)s_prof_all, (unsigned)s_prof_run);
    printf("PROF>layout samples in the draw thread: %u of %u\n", (unsigned)s_prof_draw_n, (unsigned)s_prof_run);
    for (int w = 0; w < 2; w++) {
        for (int i = 0; i < PROF_N; i++) {
            if (s_prof[w][i].n < 3) continue;
            printf("PROF>%c %08x %u\n", w ? 'r' : 'p', (unsigned)s_prof[w][i].a, (unsigned)s_prof[w][i].n);
            if ((i & 63) == 0) vTaskDelay(1);
        }
    }
    printf("PROF>layout calls %u dirty %u ms %d objects %u\n", (unsigned)s_lay_calls, (unsigned)s_lay_dirty, (int)(s_lay_us / 1000),
           (unsigned)obj_count(lv_screen_active()));   // (read without the display lock: a count for a report)
    {
        extern void glyph_cache_stats(uint32_t *letters, uint32_t *kb, uint32_t *hits, uint32_t *misses);
        uint32_t n, kb, hit, miss;
        glyph_cache_stats(&n, &kb, &hit, &miss);
        printf("PROF>layout letters kept %u in %u KB, hits %u misses %u\n", (unsigned)n, (unsigned)kb, (unsigned)hit, (unsigned)miss);
    }
    {
        extern void translate_fast_stats(uint32_t *fast, uint32_t *slow);
        uint32_t f, sl;
        translate_fast_stats(&f, &sl);
        printf("PROF>layout translates: %u moved at once, %u left to the layout pass (since boot)\n", (unsigned)f, (unsigned)sl);
    }
    {
        extern void ui_cache_stats(uint32_t *rows, uint32_t *kb, uint32_t *made, uint32_t *dropped, uint32_t *refused, uint32_t *make_ms);
        uint32_t n, kb, made, dr, ref, ms;
        ui_cache_stats(&n, &kb, &made, &dr, &ref, &ms);
        printf("PROF>layout row pictures: %u now in %u KB; made %u (%u ms in all), dropped %u, refused %u\n", (unsigned)n, (unsigned)kb,
               (unsigned)made, (unsigned)ms, (unsigned)dr, (unsigned)ref);
    }
    for (int i = 0; i < 64 && s_lay[i].n; i++) printf("PROF>l %08x %u\n", (unsigned)s_lay[i].a, (unsigned)s_lay[i].n);
    {   // objects under each child of the screen (home's panels: chat, Music, apps, ... hidden or not)
        lv_obj_t *scr = lv_screen_active();
        for (uint32_t i = 0; scr && i < lv_obj_get_child_count(scr); i++) {
            lv_obj_t *c = lv_obj_get_child(scr, i);
            uint32_t k = obj_count(c);
            if (k >= 10) printf("PROF>objects child %u%s: %u\n", (unsigned)i, lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN) ? " (hidden)" : "", (unsigned)k);
        }
        extern lv_obj_t *nav_chat_list(void);
        lv_obj_t *cl = nav_chat_list();
        if (cl) printf("PROF>objects chat list: %u under %u rows\n", (unsigned)obj_count(cl), (unsigned)lv_obj_get_child_count(cl));
    }
    printf("PROF>end\n");
}

static void serial_cmd(const char *cmd)
{
    if (!strcmp(cmd, "rowwhy")) {   // one line per row on screen: pictured, or why not (ui_cache.c)
        extern void ui_cache_why(void);
        bsp_display_lock(-1); ui_cache_why(); bsp_display_unlock();
        printf("PERF>{\"k\":\"ack\",\"cmd\":\"%s\",\"ok\":true}\n", cmd);
        return;
    }
    if (!strcmp(cmd, "rowcache 1") || !strcmp(cmd, "rowcache 0")) {
        extern void ui_cache_enable(bool on);
        ui_cache_enable(cmd[9] == '1');   // one flag, read by the LVGL task before its next frame
        printf("PERF>{\"k\":\"ack\",\"cmd\":\"%s\",\"ok\":true}\n", cmd);
        return;
    }
    if (!strcmp(cmd, "prof 1") || !strcmp(cmd, "prof 0")) {
        prof_cmd(cmd[5] == '1');
        printf("PERF>{\"k\":\"ack\",\"cmd\":\"%s\",\"ok\":true}\n", cmd);
        return;
    }
    if (!strcmp(cmd, "shot") || !strcmp(cmd, "shotdump")) {
        int w = 0, h = 0;
        uint32_t crc = sync_screen_crc(cmd[4] ? shot_row : NULL, &w, &h);
        perf_note("{\"k\":\"shot\",\"w\":%d,\"h\":%d,\"crc\":\"%08x\"}", w, h, (unsigned)crc);
        return;
    }
#if CONFIG_PUFFS_TEST_HOOKS
    // "test <command>": the test hooks over the USB cable, for a Mac with no route to the keychain's
    // Wi-Fi (the haptic calibration, 17 Dec: tools/haptic_cal.py). The reply is the hook's JSON.
    if (!strncmp(cmd, "test ", 5)) {
        static char r[512];
        r[0] = 0;
        bool tok = test_command(cmd + 5, r, sizeof(r));
        printf("TEST>%d %s\n", tok, r[0] ? r : "{}");
        return;
    }
#endif
    bool ok = nav_show(cmd);
    printf("PERF>{\"k\":\"ack\",\"cmd\":\"%s\",\"ok\":%s}\n", strstr(cmd, FIRST_ROOM_CMD) ? FIRST_ROOM_CMD "..." : cmd, ok ? "true" : "false");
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
