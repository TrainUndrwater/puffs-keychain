// board.c: Board bring-up helpers on top of Waveshare's BSP.
// (the header, board.h, describes how it is used)
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "board.h"
#include "flushwatch.h"
// 16 Dec: turning the panel (MADCTL MV) is what left the stale band at the bottom of the glass.
// A build folder made before that day keeps the old choice in its sdkconfig and silently brings the
// band back (6 PM flash, build/m11n). Stop such a build here: use a fresh folder or set ROTATION_0.
#if CONFIG_PUFFS_ROTATION != 0 && !defined(CONFIG_PUFFS_ALLOW_PANEL_TURN)
#error "CONFIG_PUFFS_ROTATION is not 0: this build folder's sdkconfig predates the upright panel (16 Dec). Build in a fresh folder (e.g. idf.py -B build/mem) or set CONFIG_PUFFS_ROTATION_0=y."
#endif
#include "freertos/task.h"
#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include <stdlib.h>
#include <string.h>

static bool s_draw_in_psram;   // the draw buffers fell back to PSRAM
bool board_draw_in_psram(void) { return s_draw_in_psram; }
static const char *TAG = "board";
static esp_io_expander_handle_t s_expander;

esp_err_t board_init(void)
{
    ESP_RETURN_ON_ERROR(bsp_i2c_init(), TAG, "I2C init failed");
    if (!board_i2c_probe(I2C_ADDR_TCA9554)) {
        ESP_LOGE(TAG, "TCA9554 IO expander not responding at 0x%02x", I2C_ADDR_TCA9554);
        return ESP_ERR_NOT_FOUND;
    }
    s_expander = bsp_io_expander_init();
    ESP_RETURN_ON_FALSE(s_expander, ESP_FAIL, TAG, "IO expander init failed");
    // P4 carries the PWR button state. Make sure it's an input.
    esp_io_expander_set_dir(s_expander, EXIO_PWR_BUTTON, IO_EXPANDER_INPUT);
    return ESP_OK;
}

i2c_master_bus_handle_t board_i2c(void) { return bsp_i2c_get_handle(); }
esp_io_expander_handle_t board_expander(void) { return s_expander; }

bool board_i2c_probe(uint8_t addr)
{
    return i2c_master_probe(bsp_i2c_get_handle(), addr, 50) == ESP_OK;
}

// ----------------------------------------------------------- display idle

// The BSP keeps its panel IO handle private, so catch it as the BSP creates
// it (the linker wraps esp_lcd_new_panel_io_spi; see CMakeLists.txt). The
// display is the only SPI panel IO on this board.
#include "esp_lcd_panel_io.h"
static esp_lcd_panel_io_handle_t s_lcd_io;

esp_err_t __real_esp_lcd_new_panel_io_spi(esp_lcd_spi_bus_handle_t bus, const esp_lcd_panel_io_spi_config_t *cfg,
                                          esp_lcd_panel_io_handle_t *ret_io);
esp_err_t __wrap_esp_lcd_new_panel_io_spi(esp_lcd_spi_bus_handle_t bus, const esp_lcd_panel_io_spi_config_t *cfg,
                                          esp_lcd_panel_io_handle_t *ret_io)
{
    // Waveshare clocks the screen's QSPI link at 40 MHz (about 22 ms to send a
    // full frame). The ESP32-S3 can drive a write-only link at 80 MHz.
    esp_lcd_panel_io_spi_config_t fast = *cfg;
    fast.pclk_hz = CONFIG_PUFFS_LCD_PCLK_MHZ * 1000 * 1000;
    esp_err_t e = __real_esp_lcd_new_panel_io_spi(bus, &fast, ret_io);
    if (e == ESP_OK && ret_io) s_lcd_io = *ret_io;
    return e;
}

#if CONFIG_PUFFS_ROTATION != 0
// Screen rotation (CONFIG_PUFFS_ROTATION). The adapter doesn't rotate QSPI
// panels in software; the CO5300 does it in hardware: MADCTL MV exchanges
// rows and columns, MX/MY pick the direction. LVGL keeps drawing the same
// 466 x 466 picture, so sprites, overlays and widgets need no change.
//   90 (clockwise):  MV|MX (0x60), logical (x, y) lands on glass (465 - y, x)
//   270:             MV|MY (0xA0), logical (x, y) lands on glass (y, 465 - x)
// The visible 466 columns start at column 6 of the controller's memory; with
// rows and columns exchanged that offset belongs to RASET (y), not CASET (x).
// The driver keeps the MADCTL value and resends it if it reinitialises.
#include "esp_lcd_panel_ops.h"
static esp_lcd_panel_handle_t s_rot_panel;

// The controller holds 480 x 480 but LVGL only ever writes 466 x 466 of it (after the row gap).
// The rows outside it are filled with a copy of LVGL's edge row next to them (margin.h), not
// black: the glass may show a couple of them, and a black one there was the line at the bottom
// (owner photo, 13 Dec 11:21 AM; fbtrace showed LVGL's own rows clean). They are rewritten when
// LVGL flushes a changed edge row (at most every 100 ms) and in main's 10 s repaint, in 2-row
// windows (the controller ignores odd-sized ones) from two small buffers that stay allocated.
#include "margin.h"
#include "lvgl.h"
static volatile bool s_margin_light, s_margin_dirty;
void board_margin_light(bool light) { if (light != s_margin_light) { s_margin_light = light; s_margin_dirty = true; } }
bool board_margin_dirty(void) { return s_margin_dirty; }

static uint16_t *s_edge;        // LVGL's rows 0 and 465 as last flushed (PSRAM), 2 x 466
static uint16_t *s_mbuf[2];     // panel-ready 2-row windows: [0] from row 0, [1] from row 465
static margin_sched_t s_sched;
static bool s_edge_changed;      // an edge row changed in this frame   // a changed edge row is written within 100 ms, never dropped

#if CONFIG_PUFFS_MARGIN_PROBE
static bool s_probe = true;
#else
static bool s_probe;
#endif
static void margins_write(void)   // display lock held, or from the LVGL task's flush
{
    if (!s_rot_panel) return;
    s_margin_dirty = false;
#if !CONFIG_PUFFS_MARGIN_COPY
    if (!s_probe) return;   // bottom-band test (16 Dec): black from boot only, never rewritten
#endif
    margin_written(&s_sched, esp_timer_get_time());
    for (int k = 0; k < 2; k++) {
        if (!s_mbuf[k]) s_mbuf[k] = heap_caps_calloc(466 * 2, 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (!s_mbuf[k]) return;
        if (s_edge) {
            margin_row(s_mbuf[k], s_edge + k * 466, 466);
            memcpy(s_mbuf[k] + 466, s_mbuf[k], 466 * 2);
        }
    }
    const int g = CONFIG_PUFFS_ROTATION_ROW_GAP;
    // the margin probe: one colour per 2-row pair instead (Kconfig help), byte-swapped for the
    // panel like LVGL's. On from the build (CONFIG_PUFFS_MARGIN_PROBE) or at run time
    // (GET /api/perf?probe=1, board_margin_probe): one photo names the rows, no extra flash.
    static uint16_t *probe;
    if (s_probe && !probe) {
        probe = heap_caps_malloc(466 * 2 * 2 * 7, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        static const uint16_t pc[7] = { 0xF800, 0x07E0, 0x001F, 0xFFE0, 0xF81F, 0x07FF, 0xFC00 };
        if (probe) for (int k = 0; k < 7; k++) for (int i = 0; i < 466 * 2; i++)
            probe[k * 466 * 2 + i] = (uint16_t)((pc[k] >> 8) | (pc[k] << 8));
    }
    esp_lcd_panel_set_gap(s_rot_panel, 0, 0);
    for (int y = 0; y < MARGIN_ADDRS; y += 2) {
        int src = margin_src(y, g);
        if (src < 0) continue;
        const uint16_t *px = s_mbuf[src ? 1 : 0];
        int k = margin_probe_slot(y);
        if (s_probe && probe && k >= 0) px = probe + k * 466 * 2;
        esp_lcd_panel_draw_bitmap(s_rot_panel, 0, y, 466, y + 2, px);
    }
    // wait for the writes above (the buffers are reused) with a NOP, not DISPON: a display-on
    // here was followed at once by the next strip's window, and the bottom band went stale
    // whenever that was the frame's last strip (16 Dec: owner photos, log showed it sent)
    if (s_lcd_io) esp_lcd_panel_io_tx_param(s_lcd_io, (0x02u << 24) | (0x00u << 8), NULL, 0);
    else esp_lcd_panel_disp_on_off(s_rot_panel, true);
    esp_lcd_panel_set_gap(s_rot_panel, 0, g);
}

void board_clear_margins(void) { margins_write(); }

// called with the display lock held (it draws on the panel like a flush)
void board_margin_probe(bool on)
{
    s_probe = on;
    margins_write();
}

// LVGL is about to send an area: keep its edge rows; rewrite the margins if one changed
static void edge_flush_cb(lv_event_t *e)
{
    const lv_area_t *a = lv_event_get_param(e);
    lv_draw_buf_t *b = lv_display_get_buf_active(lv_event_get_target(e));
    if (!a || !b || !b->data) return;
    if (!s_edge) s_edge = heap_caps_calloc(2 * 466, 2, MALLOC_CAP_SPIRAM);
    if (!s_edge) return;
    static const int rows[2] = { 0, 465 };
    bool changed = false;
    int x1 = a->x1 < 0 ? 0 : a->x1, x2 = a->x2 > 465 ? 465 : a->x2;
    for (int k = 0; k < 2 && x1 <= x2; k++) {
        if (rows[k] < a->y1 || rows[k] > a->y2) continue;
        const uint16_t *src = (const uint16_t *)(b->data + (size_t)(rows[k] - a->y1) * b->header.stride) + (x1 - a->x1);
        uint16_t *dst = s_edge + k * 466 + x1;
        size_t n = (size_t)(x2 - x1 + 1) * 2;
        if (memcmp(dst, src, n)) { memcpy(dst, src, n); changed = true; }
    }
    if (changed) s_edge_changed = true;   // written once the frame is sent (edge_frame_end_cb), never mid-frame
}

// the frame's last strip is queued: now the margins may follow it (16 Dec: writing them from
// inside the last strip's flush, between LVGL's windows, left the bottom band stale)
static void edge_frame_end_cb(lv_event_t *e)
{
    (void)e;
    if (!s_edge_changed) return;
    s_edge_changed = false;
    if (margin_on_change(&s_sched, esp_timer_get_time())) margins_write();
}

// the trailing write: a change that came inside the 100 ms gap goes out once it has passed
// (it was dropped, and a still screen kept the old margin: Music's pink on the drawer, 13 Dec)
static void margin_tick_cb(lv_timer_t *t)
{
    (void)t;
    if (margin_on_tick(&s_sched, esp_timer_get_time())) margins_write();
}
// For a minute from when the screen first lights, the margins show the probe colours (coordinator,
// 13 Dec 7:05 PM: one photo names the rows the glass shows; 20 s from boot was mostly dark), then the
// edge copies again
#define PROBE_SHOW_MS 60000
static void probe_off_cb(lv_timer_t *t)
{
    lv_timer_delete(t);
    s_probe = false;
    margins_write();
    ESP_LOGI(TAG, "margin probe colours off at %lld ms uptime (%d s on the glass): edge copies from now",
             esp_timer_get_time() / 1000, PROBE_SHOW_MS / 1000);
}
void board_margin_probe_show(void)   // display lock held: the screen has just lit
{
    s_probe = true;
    margins_write();
    lv_timer_create(probe_off_cb, PROBE_SHOW_MS, NULL);
    ESP_LOGI(TAG, "margin probe colours on at %lld ms uptime for %d s: rows 0-7 red, green, blue, yellow; 474-479 magenta, cyan, orange",
             esp_timer_get_time() / 1000, PROBE_SHOW_MS / 1000);
}
static void margin_timers_start(lv_display_t *d)
{
    lv_timer_create(margin_tick_cb, 50, NULL);
}

static void rotate_panel(esp_lcd_panel_handle_t panel)
{
    s_rot_panel = panel;
    if (!panel) return;
    bool mx = CONFIG_PUFFS_ROTATION == 90, my = CONFIG_PUFFS_ROTATION == 270;
    // Green pill (9 Dec): the panel keeps its memory across resets and
    // flashes, so a strip LVGL never writes shows whatever an old build left
    // there (the old Recording ring). Paint the controller's whole memory
    // black, unrotated and rotated, in every window width it might accept
    // (a window it doesn't take is simply dropped), before LVGL starts.
    enum { ROWS = 8 };
    uint16_t *black = heap_caps_calloc(480 * ROWS, 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    static const int widths[] = { 480, 472, 466 };
    esp_err_t e = ESP_OK;
    for (int pass = 0; pass < 2 && black; pass++) {
        esp_lcd_panel_swap_xy(panel, pass == 1);
        esp_lcd_panel_mirror(panel, pass == 1 && mx, pass == 1 && my);
        esp_lcd_panel_set_gap(panel, 0, 0);
        for (int k = 0; k < 3; k++)
            for (int y = 0; y < 480; y += ROWS) esp_lcd_panel_draw_bitmap(panel, 0, y, widths[k], y + ROWS, black);
        esp_lcd_panel_disp_on_off(panel, true);   // a command: waits for the rows above to go out
    }
    free(black);
    e = esp_lcd_panel_swap_xy(panel, true);
    if (e == ESP_OK) e = esp_lcd_panel_mirror(panel, mx, my);
    if (e == ESP_OK) e = esp_lcd_panel_set_gap(panel, 0, CONFIG_PUFFS_ROTATION_ROW_GAP);
    if (e == ESP_OK) ESP_LOGI(TAG, "screen turned %d degrees (row gap %d)", CONFIG_PUFFS_ROTATION, CONFIG_PUFFS_ROTATION_ROW_GAP);
    else ESP_LOGE(TAG, "screen rotation failed: %s", esp_err_to_name(e));
}
#else
// upright (as Waveshare and Meta's gadget SDK run it): no unwritten margin rows to manage
void board_margin_light(bool light) { (void)light; }
bool board_margin_dirty(void) { return false; }
void board_margin_probe(bool on) { (void)on; }
void board_margin_probe_show(void) {}
#endif

void board_set_rotation(int quarters)
{
#if CONFIG_PUFFS_ROTATION == 0
    quarters &= 3;
    if (bsp_display_lock(200) != ESP_OK) return;   // esp_err_t: 0 is success (it read "!lock", so it returned on success)
    lv_display_t *d = lv_display_get_default();
    if (d && (int)lv_display_get_rotation(d) != quarters) {
        lv_display_set_rotation(d, (lv_display_rotation_t)quarters);
        lv_obj_invalidate(lv_layer_top());
        ESP_LOGI(TAG, "picture turned to %d degrees (panel upright)", quarters * 90);
    }
    bsp_display_unlock();
#else
    (void)quarters;
#endif
}

// The BSP puts LVGL's two 50-line draw buffers in PSRAM. Those aren't
// aligned for DMA, so every strip is first copied into internal RAM before
// it goes to the screen (and full-screen PSRAM buffers fail outright: the
// copy doesn't fit). Draw straight into internal DMA RAM instead; fall back
// to the BSP's buffers if there isn't room.
// The CO5300 takes a window only from an even column and row, an even number
// wide and high. Odd areas (a word appearing, a pulsing ring, a heart) were
// written shifted by a pixel: a seam through the mic, a clipped first letter,
// a stray line at the bottom (owner, 9 Dec). Round every redraw out to even.
#include "esp_lv_adapter_display.h"
static void round_even(lv_area_t *a, void *ud)
{
    (void)ud;
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

// Bottom-band test c (16 Dec): once the screen has been still for 60 ms after a frame, the
// bottom strip is drawn once more. If the stale band goes away, it was a tear left on the glass
// by the frame's last strip meeting the panel's scan, not a write the panel lost.
static int64_t s_settle_at;     // when the last frame finished (0: nothing to redo)
static bool s_settle_self;      // the frame now being drawn is our own redo
static void settle_frame_cb(lv_event_t *e)
{
    (void)e;
    if (s_settle_self) { s_settle_self = false; s_settle_at = 0; return; }
    s_settle_at = esp_timer_get_time();
}
static void settle_tick_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_settle_at || esp_timer_get_time() - s_settle_at < 60000) return;
    s_settle_at = 0;
    s_settle_self = true;
    lv_area_t a = { 0, 432, 465, 465 };
    lv_obj_invalidate_area(lv_screen_active(), &a);
    lv_obj_invalidate_area(lv_layer_top(), &a);
}

lv_display_t *__real_esp_lv_adapter_register_display(const esp_lv_adapter_display_config_t *cfg);
#if defined(CONFIG_PUFFS_LCD_TE_WAIT) && CONFIG_PUFFS_LCD_TE_WAIT
// Against tearing (owner, 13 Dec): the panel reads its memory top to bottom 60 times a second
// and says so on its TE line (GPIO13). A frame's first strip is held only when sending it now
// would let the panel's scan cross our write (te_pace_logic.h); fast frames mostly go at once,
// frames too slow to ever be safe are not held at all, and no hold is longer than one period.
// No pulse seen for 60 ms: no hold, so a missing signal can never slow the display.
#include "display/lv_display_private.h"
#include "te_pace_logic.h"
#define TE_WAIT_GPIO 13
#define TE_MIN_ROWS  100   // smaller redraws (a marquee line) are not held
#define TE_MARGIN    12    // rows kept between the scan and our write
static volatile uint32_t s_te_last_us;
static bool s_te_first, s_te_timed;
static int s_te_y0, s_te_y1;
static uint32_t s_te_t0, s_te_us_row = 60;   // microseconds a row, learned from the frames before
static uint32_t s_te_frames, s_te_held, s_te_hold_us, s_te_never;
static void IRAM_ATTR te_isr(void *arg) { s_te_last_us = (uint32_t)esp_timer_get_time(); }
static void te_frame_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_REFR_START) {
        lv_display_t *d = lv_event_get_target(e);
        s_te_y0 = INT32_MAX; s_te_y1 = -1;
        for (uint32_t i = 0; i < d->inv_p; i++) {
            if (d->inv_area_joined[i]) continue;
            if (d->inv_areas[i].y1 < s_te_y0) s_te_y0 = d->inv_areas[i].y1;
            if (d->inv_areas[i].y2 > s_te_y1) s_te_y1 = d->inv_areas[i].y2;
        }
        s_te_first = true;
        s_te_timed = false;
        return;
    }
    if (code == LV_EVENT_REFR_READY) {
        if (s_te_timed) {   // how long this frame's write took, per row
            uint32_t us = (uint32_t)esp_timer_get_time() - s_te_t0, rows = (uint32_t)(s_te_y1 - s_te_y0 + 1);
            s_te_us_row = (s_te_us_row * 3 + us / rows) / 4;
        }
        return;
    }
    if (!s_te_first) return;   // only a frame's first strip is held
    s_te_first = false;
    int rows = s_te_y1 - s_te_y0 + 1;
    uint32_t now = (uint32_t)esp_timer_get_time(), phase = now - s_te_last_us;
    if (rows >= TE_MIN_ROWS && phase < 60000) {
        int d = (int)(s_te_us_row * (uint32_t)rows);
        int hold = te_pace_wait_us((int)(phase % TE_PERIOD_US), d, s_te_y0, s_te_y1, 466, TE_MARGIN);
        if (hold >= 1000) { vTaskDelay(pdMS_TO_TICKS(hold / 1000)); s_te_held++; s_te_hold_us += (uint32_t)hold; }
        else if (!te_pace_safe((int)(phase % TE_PERIOD_US), d, s_te_y0, s_te_y1, 466, TE_MARGIN)) s_te_never++;
        if (++s_te_frames % 256 == 0) {
            ESP_LOGI(TAG, "TE pace: 256 frames, %u held (%u us each on average), %u too slow to hold; %u us a row",
                     (unsigned)s_te_held, (unsigned)(s_te_held ? s_te_hold_us / s_te_held : 0), (unsigned)s_te_never, (unsigned)s_te_us_row);
            s_te_held = s_te_hold_us = s_te_never = 0;
        }
    }
    if (rows >= TE_MIN_ROWS) { s_te_t0 = (uint32_t)esp_timer_get_time(); s_te_timed = true; }
}
static void te_wait_start(lv_display_t *d)
{
    const gpio_config_t in = { .mode = GPIO_MODE_INPUT, .pin_bit_mask = 1ULL << TE_WAIT_GPIO, .intr_type = GPIO_INTR_POSEDGE };
    gpio_config(&in);
    gpio_install_isr_service(0);   // already installed is fine
    if (gpio_isr_handler_add(TE_WAIT_GPIO, te_isr, NULL) != ESP_OK) { ESP_LOGW(TAG, "TE pace: not started"); return; }
    lv_display_add_event_cb(d, te_frame_cb, LV_EVENT_REFR_START, NULL);
    lv_display_add_event_cb(d, te_frame_cb, LV_EVENT_FLUSH_START, NULL);
    lv_display_add_event_cb(d, te_frame_cb, LV_EVENT_REFR_READY, NULL);
    ESP_LOGI(TAG, "TE pace on: a frame's first strip is held only when the panel's scan would cross it (GPIO%d)", TE_WAIT_GPIO);
}
#endif

lv_display_t *__wrap_esp_lv_adapter_register_display(const esp_lv_adapter_display_config_t *cfg)
{
#if CONFIG_PUFFS_ROTATION != 0
    rotate_panel(cfg->panel);   // before LVGL's first flush
#endif
    esp_lv_adapter_display_config_t fast = *cfg;
    fast.profile.use_psram = false;
    // Internal RAM is shared with audio, Wi-Fi and file locks (milestone 2
    // aborted in fopen with 40 lines here). 24 lines = 2 x 466 x 24 x 2 = ~44 KB.
    // (One 48-line strip instead scrolled the chat a little faster, 20.8 ->
    // 22 fps, but left a doubled strip of the pal's coat at the bottom of the
    // glass, 10 Dec: back to two.)
    fast.profile.buffer_height = CONFIG_PUFFS_LCD_BUF_LINES;
#if CONFIG_PUFFS_ROTATION == 0
    // the picture is turned in flushwatch.c into a strip-sized internal buffer, which works as LVGL's
    // second buffer: LVGL keeps one (16 Dec, chat scroll 59 ms a frame with two and small pieces)
    if ((CONFIG_PUFFS_ROTATE_START & 1) && flushwatch_rot_init()) fast.profile.require_double_buffer = false;
#endif
#if CONFIG_PUFFS_LCD_BUF_SINGLE
    fast.profile.require_double_buffer = false;   // an experiment (perf/30fps): one strip twice as tall in the same RAM
#endif
#if defined(CONFIG_PUFFS_LCD_TE_GPIO) && CONFIG_PUFFS_LCD_TE_GPIO >= 0
    // Experiment (perf/30fps, owner 13 Dec: "do the sync signal if possible"): the CO5300's
    // tearing-effect line (LCD_TE, GPIO13 on this board's schematic; the BSP's init already
    // sends TEON). First proof that it pulses: count rising edges for one second. Only if it
    // looks like a panel refresh (30 to 130 a second) are strips sent in step with it.
    {
        const gpio_config_t in = { .mode = GPIO_MODE_INPUT, .pin_bit_mask = 1ULL << CONFIG_PUFFS_LCD_TE_GPIO };
        gpio_config(&in);
        int edges = 0, last = gpio_get_level(CONFIG_PUFFS_LCD_TE_GPIO);
        for (int64_t t0 = esp_timer_get_time(); esp_timer_get_time() - t0 < 1000000;) {
            int v = gpio_get_level(CONFIG_PUFFS_LCD_TE_GPIO);
            if (v && !last) edges++;
            last = v;
            esp_rom_delay_us(50);
        }
        ESP_LOGI(TAG, "TE line on GPIO%d: %d rising edges in one second", CONFIG_PUFFS_LCD_TE_GPIO, edges);
        if (edges >= 30 && edges <= 130) {
            fast.tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_TE_SYNC;
            fast.te_sync = (esp_lv_adapter_te_sync_config_t){
                .gpio_num = CONFIG_PUFFS_LCD_TE_GPIO, .time_tvdl_ms = ESP_LV_ADAPTER_TE_TVDL_DEFAULT_MS,
                .time_tvdh_ms = ESP_LV_ADAPTER_TE_TVDH_DEFAULT_MS, .bus_freq_hz = CONFIG_PUFFS_LCD_PCLK_MHZ * 1000000,
                .data_lines = 4, .bits_per_pixel = 16, .intr_type = GPIO_INTR_DISABLE,
                .refresh_window_percent = ESP_LV_ADAPTER_TE_WINDOW_PERCENT_DEFAULT,
            };
            // the adapter's TE mode draws a whole frame (434 KB) before sending it: only PSRAM has that
            fast.profile = cfg->profile;
            fast.profile.use_psram = true;
            ESP_LOGI(TAG, "TE sync on: whole frames, sent in step with the panel's refresh");
        } else ESP_LOGW(TAG, "TE sync off: that is not a panel refresh rate");
    }
#endif
    lv_display_t *d = __real_esp_lv_adapter_register_display(&fast);
    if (d) {
#if defined(CONFIG_PUFFS_LCD_TE_WAIT) && CONFIG_PUFFS_LCD_TE_WAIT
        te_wait_start(d);
#endif
        ESP_LOGI(TAG, "LVGL draw buffers: %d x %d lines in %s", fast.profile.require_double_buffer ? 2 : 1, fast.profile.buffer_height, fast.profile.use_psram ? "PSRAM" : "internal RAM");
    } else {
        ESP_LOGW(TAG, "not enough internal RAM for draw buffers, using PSRAM");
        s_draw_in_psram = true;   // main.c puts it into events.log once the card is up
        d = __real_esp_lv_adapter_register_display(cfg);
    }
    if (d) ESP_LOGI(TAG, "even-aligned redraws: %s", esp_err_to_name(esp_lv_adapter_set_area_rounder_cb(d, round_even, NULL)));
#if CONFIG_PUFFS_ROTATION == 0
    if (d) lv_display_set_rotation(d, (lv_display_rotation_t)CONFIG_PUFFS_ROTATE_START);   // before the first frame
#endif
#if CONFIG_PUFFS_ROTATION != 0
    if (d) lv_display_add_event_cb(d, edge_flush_cb, LV_EVENT_FLUSH_START, NULL);   // the margins follow the edge rows
    if (d) lv_display_add_event_cb(d, edge_frame_end_cb, LV_EVENT_REFR_READY, NULL);
    if (d) { lv_display_add_event_cb(d, settle_frame_cb, LV_EVENT_REFR_READY, NULL); lv_timer_create(settle_tick_cb, 20, NULL); }
    if (d) margin_timers_start(d);   // the trailing write
#endif
    return d;
}

// The BSP mounts the microSD card at the default 20 MHz. The card's 1-bit bus
// then tops out near 2.5 MB/s, too slow to stream smooth sprites. Ask for 40 MHz.
#include "esp_vfs_fat.h"
#include "driver/sdmmc_host.h"
#define SD_MAX_FILES 10
esp_err_t __real_esp_vfs_fat_sdmmc_mount(const char *base, const sdmmc_host_t *host, const void *slot,
                                         const esp_vfs_fat_mount_config_t *cfg, sdmmc_card_t **card);
esp_err_t __wrap_esp_vfs_fat_sdmmc_mount(const char *base, const sdmmc_host_t *host, const void *slot,
                                         const esp_vfs_fat_mount_config_t *cfg, sdmmc_card_t **card)
{
    sdmmc_host_t fast = *host;
    fast.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    // 10 files open at once, not the BSP's 5: the face player, the switcher, the moving-pal maker (2), stills,
    // the log and Wi-Fi uploads can meet right after a face is picked. The file table and
    // each file's cache live in PSRAM (CONFIG_FATFS_ALLOC_PREFER_EXTRAM), allocated as files open.
    esp_vfs_fat_mount_config_t more = *cfg;
    if (more.max_files < SD_MAX_FILES) more.max_files = SD_MAX_FILES;
    cfg = &more;
    esp_err_t e = __real_esp_vfs_fat_sdmmc_mount(base, &fast, slot, cfg, card);
    if (e == ESP_OK) {
        ESP_LOGI(TAG, "microSD bus %d kHz, %d files at once", (*card)->real_freq_khz, cfg->max_files);
        return e;
    }
    ESP_LOGW(TAG, "microSD at 40 MHz failed (%s), trying the default speed", esp_err_to_name(e));
    return __real_esp_vfs_fat_sdmmc_mount(base, host, slot, cfg, card);
}

esp_err_t board_display_idle(bool on)
{
    if (!s_lcd_io) return ESP_ERR_INVALID_STATE;
    // QSPI command framing, as the BSP sends 0x51 (brightness)
    uint32_t cmd = (0x02u << 24) | ((on ? 0x39u : 0x38u) << 8);   // IDMON / IDMOFF
    return esp_lcd_panel_io_tx_param(s_lcd_io, cmd, NULL, 0);
}

void board_display_sleep(void)
{
    bsp_display_brightness_set(0);
    if (!s_lcd_io) return;
    esp_lcd_panel_io_tx_param(s_lcd_io, (0x02u << 24) | (0x28u << 8), NULL, 0);   // display off
    vTaskDelay(pdMS_TO_TICKS(20));
    esp_lcd_panel_io_tx_param(s_lcd_io, (0x02u << 24) | (0x10u << 8), NULL, 0);   // sleep in
}

// Back from board_display_sleep (display lock held). It lights whatever its memory held when it slept: the caller
// slept it on black, and redraws everything after this.
void board_display_unsleep(void)
{
    if (!s_lcd_io) return;
    esp_lcd_panel_io_tx_param(s_lcd_io, (0x02u << 24) | (0x11u << 8), NULL, 0);   // sleep out
    vTaskDelay(pdMS_TO_TICKS(120));                                               // its supplies come up
    esp_lcd_panel_io_tx_param(s_lcd_io, (0x02u << 24) | (0x29u << 8), NULL, 0);   // display on
}
