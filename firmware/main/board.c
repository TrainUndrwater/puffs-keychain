// board.c: Board bring-up helpers on top of Waveshare's BSP.
// (the header, board.h, describes how it is used)
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_rom_sys.h"
#include "esp_attr.h"   // EXT_RAM_BSS_ATTR
#include "esp_timer.h"
#include "driver/gpio.h"
#include "board.h"
#include "flushwatch.h"
#include "use_log.h"   // the card's bus at boot (27 Dec)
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
// (owner photo, 13 Dec; fbtrace showed LVGL's own rows clean). They are rewritten when
// LVGL flushes a changed edge row (at most every 100 ms) and in main's 10 s repaint, in 2-row
// windows (the controller ignores odd-sized ones) from two small buffers that stay allocated.
#include "margin.h"
#include "lvgl.h"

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
// 13 Dec: one photo names the rows the glass shows; 20 s from boot was mostly dark), then the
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
// a stray line at the bottom (9 Dec). Round every redraw out to even.
#include "esp_lv_adapter_display.h"
#include "lcd_strip_logic.h"   // the draw strips' size (CONFIG_PUFFS_LCD_BUF_LINES)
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
#if defined(CONFIG_PUFFS_LCD_TE_GPIO) && CONFIG_PUFFS_LCD_TE_GPIO >= 0
#error "PUFFS_LCD_TE_WAIT and PUFFS_LCD_TE_GPIO both use the TE line (GPIO13): turn one off"
#endif
// Against tearing (13 Dec): the panel reads its memory top to bottom ~60 times a second
// and says so on its TE line (GPIO13; the BSP's init sends TEON, 0x35 0x00). 27 Dec: only home-face
// frames are held (sprites_face_refresh: the refresh drawing the pal player's invalidation), never a
// swipe, a scroll or another page (a hold on every frame cost 8 ms a frame). A face frame's first strip
// is held only when sending it now would let the scan cross our write (te_pace_logic.h): it then starts
// just behind the scan. Fast frames mostly go at once, frames too slow to ever be safe are not held,
// no hold is longer than one period (whole ticks, then a busy wait of at most 1 ms for the rest), and
// no pulse for 60 ms means no hold, so a missing signal can never slow the display.
// 27 Dec (against tearing in the Faces switcher): the Pals sheet too, its playing preview
// (sprites_guest_refresh) and its moves (nav_pals_moving: the slide up or down, the glide between faces, the pick's
// way home), each kind with its own counts and us-a-row. A move's write (up to the whole glass, ~28 ms) is longer
// than one scan, so it starts just behind a scan and stays behind it: that scan shows the old picture whole, the
// next one the new picture whole (te_pace_logic.h's passes), drawn top to bottom (RENDER_START below). Writes
// over ~2 scans (~30 ms) can't be placed and go at once, counted "too slow". Never under a finger.
#include "display/lv_display_private.h"
#include "te_pace_logic.h"
#include "sprites.h"
bool nav_pals_moving(void);   // nav.c (declared in nav.h, whose includes board.c needs nothing of)
bool nav_messages_up(void);   // nav.c: Messages is out (27 Dec evening: no TE hold under it)
#include "ui_pager.h"   // ui_pager_dragging: no TE hold under a finger (27 Dec)
#define TE_WAIT_GPIO 13
#define TE_MIN_ROWS  100   // smaller redraws (a blink) are not held
#define TE_K_UNSET   (-2)  // this refresh's kind not decided yet
static volatile uint32_t s_te_last_us, s_te_dt_us;
static int s_te_period = TE_PERIOD_US;   // learned from the pulses
static bool s_te_first, s_te_timed;
static int s_te_y0, s_te_y1, s_te_kind = TE_K_UNSET;
static uint32_t s_te_t0, s_te_us_row[TE_KINDS] = { 60, 60, 60 };   // microseconds a row, learned per kind
static uint32_t s_te_refr_hold;             // this refresh's hold (sprites.c leaves it out of "draw")
static EXT_RAM_BSS_ATTR board_te_counts_t s_te_n[TE_KINDS];  // since board_te_take(_kind) (PSRAM: internal RAM flat)
static void IRAM_ATTR te_isr(void *arg)
{
    uint32_t now = (uint32_t)esp_timer_get_time();
    s_te_dt_us = now - s_te_last_us;
    s_te_last_us = now;
}
static void te_hold(int us)   // whole ticks while more than 1 ms is left, then the rest exactly
{
    int64_t until = esp_timer_get_time() + us;
    while (te_pace_sleep_tick((int)(until - esp_timer_get_time()))) vTaskDelay(1);
    int64_t left = until - esp_timer_get_time();
    if (left > 0) esp_rom_delay_us((uint32_t)left);
}
static uint32_t s_te_msg_skip;   // refreshes not held because Messages was up (board_te_msg_skips)
uint32_t board_te_msg_skips(void) { return s_te_msg_skip; }
static int te_kind_now(void)   // (after every REFR_START handler: sprites.c's sets the face and preview flags there)
{
    // Messages up (27 Dec evening, Messages quiet): the hold is for home's face frames; a face frame let through under
    // the sheet (a new face's first, a rebuild) or the call's face must never make Messages' own frames wait
    if (te_pace_skip_messages(nav_messages_up())) { s_te_msg_skip++; return TE_K_NONE; }
    return te_pace_kind(sprites_face_refresh(), sprites_guest_refresh(), nav_pals_moving());
}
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
        s_te_refr_hold = 0;
        s_te_kind = TE_K_UNSET;
        return;
    }
    if (code == LV_EVENT_RENDER_START) {   // (after LVGL joined them) a Pals refresh's areas drawn top to bottom, as
        s_te_kind = te_kind_now();         // the hold reckons (sprites.c sorts a face frame's)
        if (s_te_kind == TE_K_PALS || s_te_kind == TE_K_PALS_MOVE) {
            lv_display_t *d = lv_event_get_target(e);
            for (uint32_t i = 1; i < d->inv_p; i++)
                for (uint32_t j = i; j > 0 && d->inv_areas[j - 1].y1 > d->inv_areas[j].y1; j--) {
                    lv_area_t a = d->inv_areas[j]; d->inv_areas[j] = d->inv_areas[j - 1]; d->inv_areas[j - 1] = a;
                    uint8_t f = d->inv_area_joined[j]; d->inv_area_joined[j] = d->inv_area_joined[j - 1]; d->inv_area_joined[j - 1] = f;
                }
        }
        return;
    }
    if (code == LV_EVENT_REFR_READY) {
        if (s_te_timed && s_te_kind >= 0) {   // how long this frame's write took, per row, for its kind
            uint32_t us = (uint32_t)esp_timer_get_time() - s_te_t0, rows = (uint32_t)(s_te_y1 - s_te_y0 + 1);
            s_te_us_row[s_te_kind] = (s_te_us_row[s_te_kind] * 3 + us / rows) / 4;
        }
        return;
    }
    if (!s_te_first) return;   // only a frame's first strip is held
    s_te_first = false;
    if (s_te_kind == TE_K_UNSET) s_te_kind = te_kind_now();
    int kind = s_te_kind;
    if (kind < 0) return;   // only home-face frames and the Pals sheet's (27 Dec)
    board_te_counts_t *n = &s_te_n[kind];
    {   // never while a finger is down or a page is being dragged: a tap or swipe is never delayed (27 Dec)
        lv_indev_t *in = lv_indev_get_next(NULL);
        if (te_pace_finger_skip(in && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED, ui_pager_dragging())) { n->finger++; return; }
    }
    int rows = s_te_y1 - s_te_y0 + 1;
    if (rows < TE_MIN_ROWS) { n->small++; return; }
    s_te_period = te_pace_period(s_te_period, (int)s_te_dt_us);
    uint32_t last = s_te_last_us, now = (uint32_t)esp_timer_get_time(), phase = now - last;   // (the pulse first: never ahead of now)
    if (!last || phase >= 60000) {
        n->no_pulse++;
    } else {
        int ph = (int)(phase % (uint32_t)s_te_period), d = (int)(s_te_us_row[kind] * (uint32_t)rows);
        int hold = te_pace_wait_us_p(ph, d, s_te_y0, s_te_y1, 466, TE_PACE_MARGIN, s_te_period);
        if (hold > 0) {
            te_hold(hold);
            s_te_refr_hold = (uint32_t)esp_timer_get_time() - now;
            n->held++;
            n->hold_us += s_te_refr_hold;
        } else if (te_pace_safe_p(ph, d, s_te_y0, s_te_y1, 466, TE_PACE_MARGIN, s_te_period)) {
            n->at_once++;
        } else {
            n->too_slow++;
        }
    }
    s_te_t0 = (uint32_t)esp_timer_get_time();
    s_te_timed = true;
}
static void te_wait_start(lv_display_t *d)
{
    const gpio_config_t in = { .mode = GPIO_MODE_INPUT, .pin_bit_mask = 1ULL << TE_WAIT_GPIO, .intr_type = GPIO_INTR_POSEDGE };
    gpio_config(&in);
    gpio_install_isr_service(0);   // already installed is fine
    if (gpio_isr_handler_add(TE_WAIT_GPIO, te_isr, NULL) != ESP_OK) { ESP_LOGW(TAG, "TE pace: not started"); return; }
    lv_display_add_event_cb(d, te_frame_cb, LV_EVENT_REFR_START, NULL);
    lv_display_add_event_cb(d, te_frame_cb, LV_EVENT_RENDER_START, NULL);
    lv_display_add_event_cb(d, te_frame_cb, LV_EVENT_FLUSH_START, NULL);
    lv_display_add_event_cb(d, te_frame_cb, LV_EVENT_REFR_READY, NULL);
    ESP_LOGI(TAG, "TE pace on: face and Pals frames' first strip held only when the panel's scan would cross it (GPIO%d)", TE_WAIT_GPIO);
}
bool board_te_take_kind(int kind, board_te_counts_t *c)   // display lock held
{
    if (kind < 0 || kind >= TE_KINDS) return false;
    *c = s_te_n[kind];
    c->us_row = s_te_us_row[kind];
    c->period_us = (uint32_t)s_te_period;
    memset(&s_te_n[kind], 0, sizeof(s_te_n[kind]));
    return true;
}
bool board_te_take(board_te_counts_t *c) { return board_te_take_kind(TE_K_FACE, c); }   // display lock held
uint32_t board_te_refr_hold_us(void) { return s_te_refr_hold; }
#else
bool board_te_take(board_te_counts_t *c) { (void)c; return false; }
bool board_te_take_kind(int kind, board_te_counts_t *c) { (void)kind; (void)c; return false; }
uint32_t board_te_refr_hold_us(void) { return 0; }
uint32_t board_te_msg_skips(void) { return 0; }
#endif

#if defined(CONFIG_PUFFS_TEAR_METER) && CONFIG_PUFFS_TEAR_METER
#if defined(CONFIG_PUFFS_LCD_TE_GPIO) && CONFIG_PUFFS_LCD_TE_GPIO >= 0
#error "PUFFS_TEAR_METER and PUFFS_LCD_TE_GPIO both use the TE line (GPIO13): turn one off"
#endif
// The tear meter (27 Dec, a counters-only build): every frame on every screen is judged against the panel's scan on
// its real numbers: its rows (the invalidated areas at REFR_START), when its first strip went (FLUSH_START, after any
// TE hold), when it was done (REFR_READY) and the last TE pulse. te_pace_safe_p says whether the scan came within
// TE_PACE_MARGIN rows of the write or crossed it; ui_meas adds the verdicts up per movement. Measurement only: it
// never holds or reorders a strip (a few integer sums a frame, after the frame is out).
#include "display/lv_display_private.h"
#include "tear_meter_logic.h"
#include "ui_meas.h"
#if defined(CONFIG_PUFFS_LCD_TE_WAIT) && CONFIG_PUFFS_LCD_TE_WAIT
#define TM_LAST_US() s_te_last_us   // the TE hold's own pulse times (one handler a pin)
#define TM_DT_US()   s_te_dt_us
#else
static volatile uint32_t s_tm_last_us, s_tm_dt_us;
static void IRAM_ATTR tm_isr(void *arg)   // each TE pulse: when, and how long since the one before
{
    uint32_t now = (uint32_t)esp_timer_get_time();
    s_tm_dt_us = now - s_tm_last_us;
    s_tm_last_us = now;
}
#define TM_LAST_US() s_tm_last_us
#define TM_DT_US()   s_tm_dt_us
#endif
static int s_tm_y0, s_tm_y1, s_tm_period = TE_PERIOD_US;
static bool s_tm_first;          // this refresh's first strip is still to come
static uint32_t s_tm_t0, s_tm_phase;   // when the first strip went, and how long after the last pulse (0: none sent)
static bool s_tm_waited;
static void tm_frame_cb(lv_event_t *e)   // REFR_START, FLUSH_START, REFR_READY: registered after the TE hold's
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_display_t *d = lv_event_get_target(e);
    if (code == LV_EVENT_REFR_START) {
        s_tm_y0 = INT32_MAX; s_tm_y1 = -1;
        for (uint32_t i = 0; i < d->inv_p; i++) {
            if (d->inv_area_joined[i]) continue;
            if (d->inv_areas[i].y1 < s_tm_y0) s_tm_y0 = d->inv_areas[i].y1;
            if (d->inv_areas[i].y2 > s_tm_y1) s_tm_y1 = d->inv_areas[i].y2;
        }
        s_tm_first = true;
        s_tm_t0 = 0;
        return;
    }
    if (code == LV_EVENT_FLUSH_START) {
        if (!s_tm_first) return;
        s_tm_first = false;
        uint32_t last = TM_LAST_US(), now = (uint32_t)esp_timer_get_time();   // (the pulse first: never ahead of now)
        s_tm_phase = last ? now - last : TEAR_NO_PULSE;
        s_tm_t0 = now ? now : 1;
        s_tm_waited = board_te_refr_hold_us() > 0;   // the TE hold kept this frame's first strip back
        return;
    }
    if (!s_tm_t0) return;   // REFR_READY with nothing sent
    int d_us = (int)((uint32_t)esp_timer_get_time() - s_tm_t0), rows = s_tm_y1 - s_tm_y0 + 1;
    s_tm_t0 = 0;
    s_tm_period = te_pace_period(s_tm_period, (int)TM_DT_US());
    int risk = lv_display_get_rotation(d) == LV_DISPLAY_ROTATION_0   // turned, the write isn't a line down the scan
             ? tear_frame_risk(s_tm_phase, d_us, s_tm_y0, s_tm_y1, s_tm_period) : -1;
    ui_meas_tear_frame(rows, d_us, risk, s_tm_waited);
}
static void tm_start(lv_display_t *d)
{
#if !(defined(CONFIG_PUFFS_LCD_TE_WAIT) && CONFIG_PUFFS_LCD_TE_WAIT)
    const gpio_config_t in = { .mode = GPIO_MODE_INPUT, .pin_bit_mask = 1ULL << 13, .intr_type = GPIO_INTR_POSEDGE };
    gpio_config(&in);
    gpio_install_isr_service(0);   // already installed is fine
    if (gpio_isr_handler_add(13, tm_isr, NULL) != ESP_OK) { ESP_LOGW(TAG, "tear meter: no TE pulses"); return; }
#endif
    lv_display_add_event_cb(d, tm_frame_cb, LV_EVENT_REFR_START, NULL);
    lv_display_add_event_cb(d, tm_frame_cb, LV_EVENT_FLUSH_START, NULL);
    lv_display_add_event_cb(d, tm_frame_cb, LV_EVENT_REFR_READY, NULL);
    ESP_LOGI(TAG, "tear meter on: every frame judged against the panel's scan (counts only)");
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
    // aborted in fopen with 40 lines here). Size: lcd_strip_logic.h (2 x 466 x lines x 2 bytes;
    // 40 lines since 28 Dec, ~73 KB). (One tall strip instead scrolled the chat a little faster,
    // 20.8 -> 22 fps, but left a doubled strip of the pal's coat at the bottom of the glass,
    // 10 Dec: back to two.)
    fast.profile.buffer_height = CONFIG_PUFFS_LCD_BUF_LINES;
    bool rot_buf = false;   // the turn buffer stands in for LVGL's second strip (same size, internal)
#if CONFIG_PUFFS_ROTATION == 0
    // the picture is turned in flushwatch.c into a strip-sized internal buffer, which works as LVGL's
    // second buffer: LVGL keeps one (16 Dec, chat scroll 59 ms a frame with two and small pieces)
    if ((CONFIG_PUFFS_ROTATE_START & 1) && flushwatch_rot_init()) { fast.profile.require_double_buffer = false; rot_buf = true; }
#endif
#if CONFIG_PUFFS_LCD_BUF_SINGLE
    fast.profile.require_double_buffer = false;   // an experiment (perf/30fps): one strip twice as tall in the same RAM
#endif
#if defined(CONFIG_PUFFS_LCD_TE_GPIO) && CONFIG_PUFFS_LCD_TE_GPIO >= 0
    // Experiment (perf/30fps, 13 Dec): the CO5300's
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
#if defined(CONFIG_PUFFS_TEAR_METER) && CONFIG_PUFFS_TEAR_METER
        tm_start(d);   // after the TE hold's hooks: its hold is known by our first strip
#endif
        int bufs = (fast.profile.require_double_buffer ? 2 : 1) + (rot_buf ? 1 : 0);
        if (fast.profile.use_psram)
            ESP_LOGI(TAG, "lvgl: draw buffers in PSRAM (%d lines asked, TE sync)", CONFIG_PUFFS_LCD_BUF_LINES);
        else
            ESP_LOGI(TAG, "lvgl: draw buffers %d x %dx%d (%u KB internal)", bufs, LCD_W, (int)fast.profile.buffer_height,
                     (unsigned)(lcd_strips_internal(bufs, (int)fast.profile.buffer_height) / 1024));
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
    // the bus as it came up, in battery.log once a boot (27 Dec: Pip read ~2.5 MB/s, 60-67 ms a 164 KB frame,
    // which is 20 MHz 1-bit, not the 40 MHz asked for)
    esp_err_t e = __real_esp_vfs_fat_sdmmc_mount(base, &fast, slot, cfg, card);
    if (e == ESP_OK) {
        ESP_LOGI(TAG, "microSD bus %d kHz, %d files at once", (*card)->real_freq_khz, cfg->max_files);
        use_log("card: bus %d kHz, %d-bit", (*card)->real_freq_khz, 1 << (*card)->log_bus_width);
        return e;
    }
    ESP_LOGW(TAG, "microSD at 40 MHz failed (%s), trying the default speed", esp_err_to_name(e));
    esp_err_t e2 = __real_esp_vfs_fat_sdmmc_mount(base, host, slot, cfg, card);
    if (e2 == ESP_OK && card && *card)
        use_log("card: bus %d kHz, %d-bit (40 MHz failed: %s)", (*card)->real_freq_khz, 1 << (*card)->log_bus_width, esp_err_to_name(e));
    else use_log("card: mount failed at 40 MHz (%s) and at the default (%s)", esp_err_to_name(e), esp_err_to_name(e2));
    return e2;
}

// In a talk under Messages, 4 KB (30 Dec: a moving drawing made in a talk took internal RAM to 18 KB, its largest block 8;
// 12 of it was the draw task's: a frame's own write buffer, 4 KB, and this one). The size is the host's, looked up at every
// read and write (sdmmc_cmd.c get_chunk_size)
#define CARD_PIECE 16   // sectors: SDMMC_HOST_DEFAULT's
void board_card_small(bool small)
{
    sdmmc_card_t *c = bsp_sdcard;
    if (c) c->host.unaligned_multi_block_rw_max_chunk_size = small ? CARD_PIECE / 2 : CARD_PIECE;
}

esp_err_t board_display_idle(bool on)
{
    if (!s_lcd_io) return ESP_ERR_INVALID_STATE;
    // QSPI command framing, as the BSP sends 0x51 (brightness)
    uint32_t cmd = (0x02u << 24) | ((on ? 0x39u : 0x38u) << 8);   // IDMON / IDMOFF
    return esp_lcd_panel_io_tx_param(s_lcd_io, cmd, NULL, 0);
}

// The panel's level itself, 0..255 (the BSP takes whole percents: at the bottom of a fade each is a step to see). LVGL's task or
// the display lock held, as every panel command: it waits for the strips still on the wire (at most two of 1.2 ms), never for a frame
void board_display_level(int level)
{
    const uint8_t v = (uint8_t)level;
    if (s_lcd_io) esp_lcd_panel_io_tx_param(s_lcd_io, (0x02u << 24) | (0x51u << 8), &v, 1);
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
