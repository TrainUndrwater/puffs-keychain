#include "flushwatch.h"
#include "sdkconfig.h"
#include "lcd_strip_logic.h"   // ROT_BUF_BYTES: one draw strip
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_heap_caps.h"
#include "freertos/semphr.h"
#include "lvgl.h"
#include "src/draw/lv_draw_private.h"   // lv_draw_task_t: a layer's tasks dropped when it gets no buffer
#include "layer_fail_logic.h"
#include "mem_rescue.h"
#include "bigbuf.h"
#include "use_log.h"

static const char *TAG = "flush";
#define LATE_US 500000

typedef struct { int16_t x1, y1, x2, y2; uint32_t seq; uint8_t err; } bottom_win_t;
static bottom_win_t s_bot[8];
static volatile uint32_t s_bot_n;
static volatile uint32_t s_fail_row, s_fail_total, s_late, s_layer_fail;
static volatile bool s_lost;               // a strip went unsent: the whole screen is drawn again
static volatile int64_t s_sent_at;          // when the LVGL task's strip went out (0: none waiting)
static volatile uint32_t s_seq, s_done_seq; // strips sent / "sent" interrupts seen
static TaskHandle_t s_lvgl;
static esp_timer_handle_t s_check;
static esp_lcd_panel_io_color_trans_done_cb_t s_their_cb;

esp_err_t __real_esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t p, int x1, int y1, int x2, int y2, const void *d);
esp_err_t __real_esp_lcd_panel_io_register_event_callbacks(esp_lcd_panel_io_handle_t io,
                                                           const esp_lcd_panel_io_callbacks_t *cbs, void *ctx);
void *__real_lv_draw_layer_alloc_buf(lv_layer_t *layer);

static SemaphoreHandle_t s_rot_free;   // given when the turned strip has gone out
static volatile bool s_rot_inflight;
static volatile int s_pieces_left;   // the last strip sent as two windows: the first one's done stays here
// a marked strip's "sent" time (27 Dec, the face's per-loop timing: its refresh's last strip on the panel)
static volatile uint32_t s_mark_seq;
static volatile int64_t s_mark_done;
static bool IRAM_ATTR sent_cb(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *ev, void *ctx)
{
    if (s_pieces_left > 0) { s_pieces_left--; return false; }
    s_done_seq = s_seq;
    if ((int32_t)(s_done_seq - s_mark_seq) >= 0 && !s_mark_done) s_mark_done = esp_timer_get_time();
    s_sent_at = 0;
    if (s_rot_inflight) {   // a turned strip: LVGL was told when it was copied; free the turn buffer
        s_rot_inflight = false;
        BaseType_t woke = pdFALSE;
        xSemaphoreGiveFromISR(s_rot_free, &woke);
        return woke == pdTRUE;
    }
    return s_their_cb ? s_their_cb(io, ev, ctx) : false;
}

static void check_cb(void *arg)
{
    int64_t at = s_sent_at;
    if (!at || esp_timer_get_time() - at < LATE_US || s_done_seq == s_seq) return;
    s_sent_at = 0;
    s_late++;
    s_lost = true;   // Meta's gadget SDK redraws everything after a lost band: nothing stays stale
    if (s_late == 1 || s_late % 20 == 0)
        ESP_LOGE(TAG, "a strip unsent after %d ms (%u times): waking the LVGL task", LATE_US / 1000, (unsigned)s_late);
    if (s_lvgl) xTaskNotifyGive(s_lvgl);   // the adapter waits on this with no timeout
}

esp_err_t __wrap_esp_lcd_panel_io_register_event_callbacks(esp_lcd_panel_io_handle_t io,
                                                           const esp_lcd_panel_io_callbacks_t *cbs, void *ctx)
{
    if (!cbs || !cbs->on_color_trans_done) return __real_esp_lcd_panel_io_register_event_callbacks(io, cbs, ctx);
    esp_lcd_panel_io_callbacks_t mine = *cbs;
    s_their_cb = cbs->on_color_trans_done;
    mine.on_color_trans_done = sent_cb;
    if (!s_check) {
        const esp_timer_create_args_t a = { .callback = check_cb, .name = "flushwatch",
                                            .skip_unhandled_events = true }   /* never wakes a sleeping chip */;
        if (esp_timer_create(&a, &s_check) == ESP_OK) esp_timer_start_periodic(s_check, 250000);
    }
    return __real_esp_lcd_panel_io_register_event_callbacks(io, &mine, ctx);
}

// Turned pictures without turning the panel (16 Dec): MADCTL MV left the frame's last strip stale
// on the glass for a week and a half, and the upright panel (Meta's gadget SDK runs it so) cleared
// it at once. So the panel stays upright and LVGL's display rotation is applied here: 180 by
// reversing the strip in place, 90 and 270 by copying the strip, turned, into one internal DMA
// buffer the size of a strip, sent as one window. LVGL's strip is free once copied, so LVGL is told
// "flushed" at once and draws the next strip while this one goes out (LVGL keeps one draw buffer
// in this build: the turn buffer is the second, the same RAM as before).
// Measured 16 Dec, chat scroll: six small windows a strip, each waiting for the one before, 59 ms
// a frame (14 fps; 28.5 before the turn); one PSRAM window, 364 ms (PSRAM is no source for this bus).
// Touch follows by itself: LVGL turns pointer input by the same display rotation.
#define ROT_BUF_BYTES lcd_strip_bytes(CONFIG_PUFFS_LCD_BUF_LINES)   // one draw strip (lcd_strip_logic.h)
static uint16_t *s_rot_buf;

bool flushwatch_rot_init(void)   // board.c, before LVGL takes its draw buffer
{
    if (s_rot_buf) return true;
    s_rot_buf = heap_caps_malloc(ROT_BUF_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    s_rot_free = xSemaphoreCreateBinary();
    if (!s_rot_buf || !s_rot_free) { ESP_LOGE(TAG, "no internal RAM to turn the picture"); return false; }
    xSemaphoreGive(s_rot_free);
    return true;
}

static void reverse16(uint16_t *a, size_t n)
{
    for (size_t i = 0, j = n - 1; i < j; i++, j--) { uint16_t t = a[i]; a[i] = a[j]; a[j] = t; }
}

static esp_err_t send_turned(esp_lcd_panel_handle_t p, int x1, int y1, int x2, int y2, const uint16_t *src, bool r90)
{
    const int w = x2 - x1, h = y2 - y1;   // LVGL's strip: w x h; on the panel it becomes h wide, w tall
    if (!s_rot_buf || (size_t)w * h * 2 > ROT_BUF_BYTES) return ESP_ERR_NO_MEM;
    if (xSemaphoreTake(s_rot_free, pdMS_TO_TICKS(300)) != pdTRUE) s_late++;   // the last one never finished: go on
    // LVGL ROTATION_90: panel x = y, panel y = 465 - x. ROTATION_270: panel x = 465 - y, panel y = x.
    const int px1 = r90 ? y1 : 466 - y2, py1 = r90 ? 466 - x2 : x1;
    uint16_t *dst = s_rot_buf;
    for (int r = 0; r < w; r++, dst += h) {   // panel row py1 + r, columns px1 .. px1 + h
        // the panel's byte order is set here, in the same pass (the adapter's swap is skipped: below)
        if (r90) { const uint16_t *s = src + (w - 1 - r); for (int c = 0; c < h; c++) dst[c] = __builtin_bswap16(s[c * w]); }
        else { const uint16_t *s = src + (size_t)(h - 1) * w + r; for (int c = 0; c < h; c++) dst[c] = __builtin_bswap16(s[-(c * w)]); }
    }
    s_pieces_left = 0;
    s_rot_inflight = true;
    esp_err_t e = __real_esp_lcd_panel_draw_bitmap(p, px1, py1, px1 + h, py1 + w, s_rot_buf);
    if (e != ESP_OK) { s_rot_inflight = false; xSemaphoreGive(s_rot_free); return e; }
    lv_display_t *d = lv_display_get_default();
    if (d) lv_display_flush_ready(d);   // LVGL's strip is copied: draw the next one now
    return ESP_OK;
}

// The adapter swaps each strip's bytes for the panel before sending it (11% of a frame, General
// Firmware's profile, 16 Dec). A turned strip is copied anyway, so send_turned swaps as it copies,
// and the adapter's pass is skipped for the LVGL task's flushes while the picture is turned 90/270.
void __real_lv_draw_sw_rgb565_swap(void *buf, uint32_t buf_size_px);
void __wrap_lv_draw_sw_rgb565_swap(void *buf, uint32_t buf_size_px)
{
#if CONFIG_PUFFS_ROTATION == 0
    if (s_rot_buf && s_lvgl && xTaskGetCurrentTaskHandle() == s_lvgl && (lv_display_get_rotation(NULL) & 1)) return;
#endif
    __real_lv_draw_sw_rgb565_swap(buf, buf_size_px);
}

esp_err_t __wrap_esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t p, int x1, int y1, int x2, int y2, const void *d)
{
    bool lvgl = false;
    if (!s_lvgl && !strcmp(pcTaskGetName(NULL), "lvgl")) s_lvgl = xTaskGetCurrentTaskHandle();
    lvgl = s_lvgl && xTaskGetCurrentTaskHandle() == s_lvgl;
    if (lvgl) { s_seq++; s_sent_at = esp_timer_get_time(); }
#if CONFIG_PUFFS_LAST_WINDOW_PAST_EDGE
    // bottom-band test 2: the last strip's window ends 2 rows past LVGL's edge (rows 466-467
    // repeat row 465; the buffer holds CONFIG_PUFFS_LCD_BUF_LINES rows, the last strip fewer)
    if (lvgl && y2 == 466 && x1 == 0 && x2 == 466 && y2 - y1 + 2 <= CONFIG_PUFFS_LCD_BUF_LINES) {
        uint16_t *px = (uint16_t *)d, *last = px + (size_t)(y2 - y1 - 1) * 466;
        memcpy(last + 466, last, 466 * 2);
        memcpy(last + 2 * 466, last, 466 * 2);
        y2 += 2;
    }
#endif
    esp_err_t e;
#if CONFIG_PUFFS_ROTATION == 0
    lv_display_rotation_t rot = lvgl ? lv_display_get_rotation(NULL) : LV_DISPLAY_ROTATION_0;
    if (rot == LV_DISPLAY_ROTATION_180) {
        reverse16((uint16_t *)d, (size_t)(x2 - x1) * (y2 - y1));
        int t = x1; x1 = 466 - x2; x2 = 466 - t;
        t = y1; y1 = 466 - y2; y2 = 466 - t;
    } else if (rot == LV_DISPLAY_ROTATION_90 || rot == LV_DISPLAY_ROTATION_270) {
        e = send_turned(p, x1, y1, x2, y2, d, rot == LV_DISPLAY_ROTATION_90);
        goto sent;
    }
#endif
#if CONFIG_PUFFS_SPLIT_LAST_STRIP
    // bottom-band test (16 Dec): the frame's last strip goes as two windows of even height; the
    // pieces finish in order on the panel's one SPI queue, so only the second tells LVGL
    if (lvgl && y2 >= 466 && y2 - y1 >= 8) {
        int mid = y1 + (((y2 - y1) / 2) & ~1);
        s_pieces_left = 1;
        e = __real_esp_lcd_panel_draw_bitmap(p, x1, y1, x2, mid, d);
        if (e == ESP_OK) e = __real_esp_lcd_panel_draw_bitmap(p, x1, mid, x2, y2, (const uint8_t *)d + (size_t)(mid - y1) * (x2 - x1) * 2);
        else s_pieces_left = 0;
    } else
#endif
    e = __real_esp_lcd_panel_draw_bitmap(p, x1, y1, x2, y2, d);
#if CONFIG_PUFFS_ROTATION == 0
sent:
#endif
    if (lvgl && y2 > 440) s_bot[s_bot_n++ & 7] = (bottom_win_t){ x1, y1, x2, y2, s_seq, e != ESP_OK };
    if (e == ESP_OK) { s_fail_row = 0; return e; }
    if (lvgl) { s_sent_at = 0; s_done_seq = s_seq; }
    s_fail_total++;
    s_fail_row++;
    if (s_fail_total == 1 || s_fail_total % 50 == 0)
        ESP_LOGE(TAG, "panel write failed: %s (%u times, %u in a row)", esp_err_to_name(e), (unsigned)s_fail_total, (unsigned)s_fail_row);
    vTaskDelay(pdMS_TO_TICKS(s_fail_row >= 10 ? 20 : 1));   // not a tight redraw loop holding the lock
    return e;
}

// The layer's waiting tasks marked done, so LVGL stops asking for its buffer (layer_fail_logic.h). None of them is
// being drawn (that needs the buffer). A layer-blend task whose own layer still has tasks is left: it comes back here
// once that layer is done, and goes then. The parent blends a layer with no buffer as nothing (lv_draw_sw_layer).
static int drop_layer_tasks(lv_layer_t *layer)
{
    int n = 0;
    for (lv_draw_task_t *t = layer->draw_task_head; t; t = t->next) {
        if (t->state == LV_DRAW_TASK_STATE_IN_PROGRESS || t->state == LV_DRAW_TASK_STATE_FINISHED) continue;
        if (t->type == LV_DRAW_TASK_TYPE_LAYER) {
            const lv_draw_image_dsc_t *d = t->draw_dsc;
            const lv_layer_t *src = d ? (const lv_layer_t *)d->src : NULL;
            if (src && src->draw_task_head) continue;
        }
        t->state = LV_DRAW_TASK_STATE_FINISHED;
        n++;
    }
    if (n) lv_draw_dispatch_request();
    return n;
}

static layer_fail_t s_lf = LAYER_FAIL_INIT;
void *__wrap_lv_draw_layer_alloc_buf(lv_layer_t *layer)
{
    void *b = __real_lv_draw_layer_alloc_buf(layer);
    if (b) { layer_fail_ok(&s_lf); return b; }
    static int64_t said, told;   // at most once a second (serial) / every 5 s (battery.log): LVGL retries this at once, in a loop
    int64_t now = esp_timer_get_time();
    s_layer_fail++;
    int w = (int)lv_area_get_width(&layer->buf_area), h = (int)lv_area_get_height(&layer->buf_area);
    if (s_layer_fail == 1 || now - said > 1000000) {
        said = now;
        ESP_LOGE(TAG, "no memory for a %dx%d layer (%u times; PSRAM free %u KB)", w, h, (unsigned)s_layer_fail,
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    }
    // never an endless retry under the display lock (27 Dec 16:56 freeze): free, wait a little, then drop it
    int act = layer_fail_step(&s_lf, now / 1000);
    if (act == LAYER_FAIL_FREE_RETRY) {
        mem_rescue_give();   // the last-resort block, if it's in
        bigbuf_trim_all();   // the frame pool's spares (its own short lock; nobody waits for the display holding it)
        b = __real_lv_draw_layer_alloc_buf(layer);
        if (b) { layer_fail_ok(&s_lf); return b; }
    } else if (act == LAYER_FAIL_WAIT) {
        vTaskDelay(1);   // a tick for the others (a freeing task, the rescue) instead of a tight loop
    } else {
        int n = drop_layer_tasks(layer);
        if (!told || now - told > 5000000) {
            told = now;
            use_log("draw: no room for a %dx%d layer, its drawing skipped (%d tasks; %u misses, %u skipped; PSRAM free %u "
                    "largest %u KB)", w, h, n, (unsigned)s_lf.misses, (unsigned)s_lf.drops,
                    (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                    (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        }
    }
    return NULL;
}

flushwatch_counts_t flushwatch_counts(void)
{
    return (flushwatch_counts_t){ s_fail_total, s_late, s_layer_fail };
}

void flushwatch_bottom_log(const char *why)
{
    char out[8 * 32 + 1];
    int n = 0;
    uint32_t k = s_bot_n, from = k > 8 ? k - 8 : 0;
    out[0] = 0;
    for (uint32_t i = from; i < k && n < (int)sizeof(out) - 32; i++) {
        bottom_win_t w = s_bot[i & 7];
        n += snprintf(out + n, sizeof(out) - n, " %d,%d-%d,%d%s%s", w.x1, w.y1, w.x2, w.y2, w.err ? " FAILED" : "",
                      s_done_seq >= w.seq ? "" : " unfinished");
    }
    ESP_LOGI(TAG, "%s: last windows reaching rows 440-465 (x1,y1-x2,y2 excl.):%s", why, k ? out : " none");
}

// Bottom band (16 Dec, from Meta's gadget SDK, which never sends a panel command while a band
// is on the wire): a command from any task but LVGL's (brightness, idle mode, sleep) first waits
// until LVGL's last strip has gone out. LVGL lets go of the display lock with the frame's last
// strip still being sent, which is the strip that goes stale on the glass.
esp_err_t __real_esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io, int cmd, const void *param, size_t size);
static volatile uint32_t s_cmd_waited;
esp_err_t __wrap_esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io, int cmd, const void *param, size_t size)
{
    if (s_lvgl && xTaskGetCurrentTaskHandle() != s_lvgl && s_done_seq != s_seq) {
        s_cmd_waited++;
        for (int i = 0; i < 50 && s_done_seq != s_seq; i++) vTaskDelay(1);
        static int said;
        if (said < 3 || s_cmd_waited % 100 == 0) { said++; ESP_LOGI(TAG, "panel command 0x%x waited for the last strip (%u times)", (cmd >> 8) & 0xFF, (unsigned)s_cmd_waited); }
    }
    return __real_esp_lcd_panel_io_tx_param(io, cmd, param, size);
}

void flushwatch_mark(void)   // the LVGL task, after a refresh: its last strip is the newest one handed over
{
    s_mark_seq = s_seq;
    s_mark_done = 0;
    if ((int32_t)(s_done_seq - s_mark_seq) >= 0) s_mark_done = esp_timer_get_time();   // already sent
}
int64_t flushwatch_mark_done(void) { return s_mark_done; }

bool flushwatch_take_lost(void)
{
    bool l = s_lost;
    s_lost = false;
    return l;
}
