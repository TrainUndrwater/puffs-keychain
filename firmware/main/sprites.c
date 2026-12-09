#include <fcntl.h>
#include "nvs.h"
#include <math.h>
#include "sprites.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "bsp/esp-bsp.h"
#include "storage.h"

static const char *TAG = "sprites";
// Card reads go through a small internal DMA buffer (multi-sector reads).
// With Wi-Fi (milestone 4+) internal RAM is for the radio: 8 KB, not 16 KB.
// Measured: 16 KB 70 ms/frame, none 76 ms/frame, so little is lost.
#if CONFIG_PUFFS_MILESTONE >= 4
#define BOUNCE_BYTES 8192
#else
#define BOUNCE_BYTES 16384
#endif
static const char *NAMES[SPR_COUNT] = { "idle", "listening", "thinking", "saved", "working", "weather", "notes", "confirm", "sleep", "dizzy", "fall", "wake" };

typedef struct __attribute__((packed)) {
    char magic[4];
    uint8_t version, format;
    uint16_t w, h, frames, loop_ms;
} sprite_hdr_t;

static lv_obj_t *s_img, *s_mirror[2];
static volatile sprite_state_t s_want = SPR_IDLE;
static volatile bool s_paused;
static volatile bool s_reopen;   // the pal changed: reopen the current row
static volatile uint8_t s_hold;   // UI motion in progress (bit per reason)
static bool s_active;
static uint16_t s_w, s_h;
static uint8_t *s_buf[2];               // double buffer in PSRAM
static lv_image_dsc_t s_dsc[2];
static char s_dir[64];

static volatile bool s_low_color;
void sprites_set_low_color(bool on) { s_low_color = on; }

static FILE *open_file(const char *name, sprite_hdr_t *h);
static FILE *open_state(sprite_state_t st, sprite_hdr_t *h)
{
    if (st == SPR_SLEEP && s_low_color) {
        FILE *f = open_file("sleep8", h);
        if (f) return f;
    }
    return open_file(NAMES[st], h);
}

static FILE *open_file(const char *name, sprite_hdr_t *h)
{
    char path[96];
    snprintf(path, sizeof(path), "%s/%s.bin", s_dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fread(h, sizeof(*h), 1, f) != 1 || memcmp(h->magic, "PSPR", 4) || (h->version != 1 && h->version != 2) || h->format != 0 ||
        h->w != s_w || h->h != s_h || h->frames == 0) {
        ESP_LOGW(TAG, "%s: bad header or size differs from idle.bin", path);
        fclose(f);
        return NULL;
    }
    return f;
}

static int64_t loop_read_us, n_loop_read;
static uint8_t *bounce;                     // internal DMA buffer for card reads
static uint8_t *s_stage;                    // version 2: one packed frame, as read from the card

// Read n bytes through the internal bounce buffer (reading straight into
// PSRAM makes the SD driver fetch one 512-byte sector at a time).
static size_t read_all(int fd, uint8_t *dst, size_t n)
{
    if (!bounce) bounce = heap_caps_malloc(BOUNCE_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!bounce) return read(fd, dst, n);
    size_t got = 0;
    ssize_t k;
    while (got < n && (k = read(fd, bounce, n - got < BOUNCE_BYTES ? n - got : BOUNCE_BYTES)) > 0) {
        memcpy(dst + got, bounce, k);
        got += k;
    }
    return got;
}

// Version 2 frames are row-trimmed: per row, u16 first x and u16 count, then
// that many RGB565 pixels; everything else is black (pixels off). A frame is
// u32 byte count + rows. About 40% of a full frame, so it reads faster.
static uint16_t *s_span[2];   // per frame buffer, per row: [x0, x1) last drawn there

static bool unpack_rows(const uint8_t *p, size_t len, int slot, uint16_t w, uint16_t h)
{
    // Clear only what the last frame in this buffer drew outside the new
    // row's span: clearing the whole 434 KB frame in PSRAM each time slowed
    // everything sharing PSRAM (LVGL reads the other buffer at the same time).
    uint8_t *dst = s_buf[slot];
    uint16_t *span = s_span[slot];
    const uint8_t *end = p + len;
    for (uint16_t y = 0; y < h; y++) {
        if (end - p < 4) return false;
        uint16_t x0 = p[0] | p[1] << 8, n = p[2] | p[3] << 8;
        p += 4;
        if (x0 + n > w || end - p < n * 2) return false;
        uint8_t *row = dst + (size_t)y * w * 2;
        uint16_t o0 = span[2 * y], o1 = span[2 * y + 1], x1 = x0 + n;
        if (n == 0) x0 = x1 = o0;   // empty row: clear all of the old span
        if (o0 < x0) memset(row + o0 * 2, 0, ((o1 < x0 ? o1 : x0) - o0) * 2);
        if (o1 > x1) { uint16_t a = o0 > x1 ? o0 : x1; memset(row + a * 2, 0, (o1 - a) * 2); }
        memcpy(row + x0 * 2, p, n * 2);
        span[2 * y] = n ? x0 : 0;
        span[2 * y + 1] = n ? x1 : 0;
        p += n * 2;
    }
    return true;
}

static volatile int64_t s_hold_since;
void sprites_hold(uint8_t bit, bool on)
{
    if (on) { if (!s_hold) s_hold_since = esp_timer_get_time(); s_hold |= bit; }
    else s_hold &= ~bit;
}
// A slide that gets cut short (a new touch deletes its animation) never runs
// its "done" callback, so a hold could stick and freeze the fox: holds expire.
static bool held(void)
{
    // bits 1..4 are slide holds and expire; 8 and up (a full-screen app is
    // covering the pal) last until released
    if ((s_hold & 7) && esp_timer_get_time() - s_hold_since > 1500000) {
        ESP_LOGW(TAG, "hold %u expired", (unsigned)(s_hold & 7));
        s_hold &= ~7;
    }
    return s_hold != 0;
}

// Always-on overlay, stamped into each frame instead of drawn by LVGL: an
// edge ring and a solid black band at the bottom. As LVGL objects over a
// full-screen image they were redrawn under every frame (renders went from
// ~30 to ~80-120 ms); stamping costs a few hundred row writes per frame.
static volatile bool s_ov_on, s_ov_reset, s_r2_on;
static uint16_t s_r2_color;
static int s_r2_inset, s_r2_width;
void sprites_set_ring2(bool on, uint32_t rgb, int inset, int width)
{
    s_r2_color = lv_color_to_u16(lv_color_hex(rgb));
    s_r2_inset = inset;
    s_r2_width = width;
    if (s_r2_on && !on) s_ov_reset = true;
    s_r2_on = on;
}
static uint16_t s_ov_color;
static int s_ov_band, s_ov_width;
void sprites_set_overlay(bool on, uint32_t rgb, int ring_px, int band_px)
{
    s_ov_color = lv_color_to_u16(lv_color_hex(rgb));
    s_ov_width = ring_px;
    s_ov_band = band_px;
    if (s_ov_on && !on) s_ov_reset = true;   // next frames clear the old ring fully
    s_ov_on = on;
}
static void stamp_ring(uint16_t *px, int w, int h, int r, int width, uint16_t color)
{
    int cx = w / 2, cy = h / 2, ri = r - width;
    for (int y = cy - r; y < cy + r; y++) {
        if (y < 0 || y >= h) continue;
        int dy = y - cy, dy2 = dy * dy;
        if (dy2 > r * r) continue;
        uint16_t *row = px + (size_t)y * w;
        int xo = (int)sqrtf((float)(r * r - dy2));
        int xi = dy2 < ri * ri ? (int)sqrtf((float)(ri * ri - dy2)) : 0;
        int a0 = cx - xo < 0 ? 0 : cx - xo, b1 = cx + xo > w ? w : cx + xo;
        for (int x = a0; x < cx - xi; x++) row[x] = color;
        for (int x = cx + xi; x < b1; x++) row[x] = color;
    }
}

static void stamp_overlay(uint8_t *buf, int w, int h)
{
    if (s_r2_on) stamp_ring((uint16_t *)buf, w, h, (w < h ? w : h) / 2 - s_r2_inset, s_r2_width, s_r2_color);
    if (!s_ov_on) return;
    uint16_t *px = (uint16_t *)buf;
    int r = (w < h ? w : h) / 2, cx = w / 2, cy = h / 2, ri = r - s_ov_width;
    int band_top = h - s_ov_band;
    for (int y = 0; y < h; y++) {
        uint16_t *row = px + (size_t)y * w;
        if (y >= band_top) { memset(row, 0, w * 2); }
        int dy = y - cy, dy2 = dy * dy;
        if (dy2 > r * r) continue;
        int xo = (int)sqrtf((float)(r * r - dy2));
        int xi = dy2 < ri * ri ? (int)sqrtf((float)(ri * ri - dy2)) : 0;
        int a0 = cx - xo, a1 = cx - xi, b0 = cx + xi, b1 = cx + xo;
        if (a0 < 0) a0 = 0;
        if (b1 > w) b1 = w;
        for (int x = a0; x < a1; x++) row[x] = s_ov_color;
        for (int x = b0; x < b1; x++) row[x] = s_ov_color;
    }
}

static void player_task(void *arg)
{
    sprite_state_t cur = SPR_COUNT;
    bool cur_low = false;
    sprite_hdr_t h = {0};
    FILE *f = NULL;
    int frame = 0, slot = 0;
    size_t frame_bytes = (size_t)s_w * s_h * 2;
    for (;;) {
        // While a note records, the card belongs to the recorder: hold the
        // current frame instead of streaming 200 KB frames alongside it.
        if (s_paused || held()) { vTaskDelay(pdMS_TO_TICKS(s_paused ? 100 : 20)); continue; }
        sprite_state_t want = s_want;
        bool low = s_low_color;
        if (want != cur || !f || (want == SPR_SLEEP && low != cur_low) || s_reopen) {
            s_reopen = false;
            cur_low = low;
            if (f) fclose(f);
            f = open_state(want, &h);
            if (!f && want != SPR_IDLE) f = open_state(SPR_IDLE, &h);   // missing row: idle
            cur = want;
            frame = 0;
            if (!f) {
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
        }
        TickType_t t0 = xTaskGetTickCount();
        int fd = fileno(f);   // frames are read with read(): stdio would fetch them in small pieces
        static int64_t loop_t0;
        if (frame == h.frames && loop_t0 && n_loop_read) {   // one line per finished loop
            ESP_LOGI(TAG, "%s: loop %d ms (target %d), %d frames, card read %d ms/frame%s; internal RAM free %u KB (lowest %u KB)",
                     NAMES[cur], (int)((esp_timer_get_time() - loop_t0) / 1000), h.loop_ms, h.frames,
                     (int)(loop_read_us / n_loop_read / 1000), bounce ? "" : " (no read buffer)",
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));
        }
        if (frame == 0 || frame == h.frames) {
            loop_t0 = esp_timer_get_time();
            loop_read_us = n_loop_read = 0;
            frame = 0;
            lseek(fd, sizeof(h), SEEK_SET);
        }
        int64_t r0 = esp_timer_get_time();
        size_t got = 0;
        bool ok;
        if (h.version == 2) {
            uint32_t len = 0;
            if (!s_stage) s_stage = heap_caps_malloc((size_t)s_w * s_h * 2 + s_h * 4, MALLOC_CAP_SPIRAM);
            for (int i = 0; i < 2; i++)   // spans start "whole row", so the first frames clear any old picture
                if (!s_span[i]) {
                    s_span[i] = heap_caps_malloc(s_h * 4, MALLOC_CAP_SPIRAM);
                    for (int y = 0; s_span[i] && y < s_h; y++) { s_span[i][2 * y] = 0; s_span[i][2 * y + 1] = s_w; }
                }
            if (s_ov_reset && s_span[0] && s_span[1]) {   // overlay just went off: clear whole rows twice (both buffers)
                for (int i = 0; i < 2; i++)
                    for (int y = 0; y < s_h; y++) { s_span[i][2 * y] = 0; s_span[i][2 * y + 1] = s_w; }
                s_ov_reset = false;
            }
            ok = s_stage && s_span[0] && s_span[1] && read(fd, &len, 4) == 4 && len <= (size_t)s_w * s_h * 2 + s_h * 4 &&
                 read_all(fd, s_stage, len) == len && unpack_rows(s_stage, len, slot, s_w, s_h);
        } else {
            got = read_all(fd, s_buf[slot], frame_bytes);
            ok = got == frame_bytes;
        }
        loop_read_us += esp_timer_get_time() - r0;
        n_loop_read++;
        if (!ok) {
            fclose(f);
            f = NULL;
            continue;
        }
        if (s_ov_on || s_r2_on) stamp_overlay(s_buf[slot], s_w, s_h);
        bsp_display_lock(-1);
        lv_image_set_src(s_img, &s_dsc[slot]);
        lv_obj_invalidate(s_img);
        for (int m = 0; m < 2; m++)
            // ask the parent: an image with no picture yet has no size, so it never looks visible
            if (s_mirror[m] && lv_obj_is_visible(lv_obj_get_parent(s_mirror[m]))) lv_image_set_src(s_mirror[m], &s_dsc[slot]);
        bsp_display_unlock();
        slot ^= 1;
        frame++;
        TickType_t period = pdMS_TO_TICKS(h.loop_ms / h.frames);
        vTaskDelayUntil(&t0, period ? period : 1);   // if the card is slow, it just plays slower
    }
}

// ------------------------------------------------------------------ pals
// Which pal plays is saved in NVS ("puffs"/"pal"); the Kconfig set is the default.
static char s_pal[16];

static bool read_hdr(const char *pal, sprite_hdr_t *h)
{
    char path[96];
    snprintf(path, sizeof(path), "/sdcard/puffs/sprites/%s/idle.bin", pal);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(h, sizeof(*h), 1, f) == 1 && !memcmp(h->magic, "PSPR", 4) && (h->version == 1 || h->version == 2) &&
              h->format == 0 && h->w > 0 && h->w <= 466 && h->h > 0 && h->h <= 466;
    fclose(f);
    return ok;
}

bool sprites_pal_present(const char *pal)
{
    sprite_hdr_t h;
    return storage_ready() && read_hdr(pal, &h) && (!s_w || (h.w == s_w && h.h == s_h));
}

const char *sprites_pal(void) { return s_pal; }

bool sprites_set_pal(const char *pal)
{
    if (!sprites_pal_present(pal)) return false;
    strlcpy(s_pal, pal, sizeof(s_pal));
    snprintf(s_dir, sizeof(s_dir), "/sdcard/puffs/sprites/%s", s_pal);
    s_reopen = true;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) {
        nvs_set_str(n, "pal", s_pal);
        nvs_commit(n);
        nvs_close(n);
    }
    ESP_LOGI(TAG, "pal: %s", s_pal);
    return true;
}

// First idle frame of a pal as a still picture (PSRAM, w x h RGB565), for the
// Pals app and the Apps tile. Free with heap_caps_free.
uint8_t *sprites_load_still(const char *pal, int *w, int *h)
{
    sprite_hdr_t hd;
    if (!storage_ready() || !read_hdr(pal, &hd)) return NULL;
    char path[96];
    snprintf(path, sizeof(path), "/sdcard/puffs/sprites/%s/idle.bin", pal);
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    size_t bytes = (size_t)hd.w * hd.h * 2;
    uint8_t *buf = heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM), *stage = NULL;
    bool ok = buf && lseek(fd, sizeof(hd), SEEK_SET) == sizeof(hd);
    if (ok && hd.version == 2) {
        uint32_t len = 0;
        stage = heap_caps_malloc(bytes + hd.h * 4, MALLOC_CAP_SPIRAM);
        ok = stage && read(fd, &len, 4) == 4 && len <= bytes + hd.h * 4 && read_all(fd, stage, len) == len;
        // unpack without the span bookkeeping (buffer starts black)
        const uint8_t *p = stage, *end = stage + len;
        for (int y = 0; ok && y < hd.h; y++) {
            if (end - p < 4) { ok = false; break; }
            uint16_t x0 = p[0] | p[1] << 8, n = p[2] | p[3] << 8;
            p += 4;
            if (x0 + n > hd.w || end - p < n * 2) { ok = false; break; }
            memcpy(buf + ((size_t)y * hd.w + x0) * 2, p, n * 2);
            p += n * 2;
        }
    } else if (ok) {
        ok = read_all(fd, buf, bytes) == bytes;
    }
    close(fd);
    heap_caps_free(stage);
    if (!ok) { heap_caps_free(buf); return NULL; }
    *w = hd.w;
    *h = hd.h;
    return buf;
}

bool sprites_start(lv_obj_t *img)
{
    if (!storage_ready()) return false;
    strlcpy(s_pal, CONFIG_PUFFS_SPRITE_SET, sizeof(s_pal));
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) {
        char saved[16];
        size_t len = sizeof(saved);
        sprite_hdr_t hd;
        if (nvs_get_str(n, "pal", saved, &len) == ESP_OK && read_hdr(saved, &hd)) strlcpy(s_pal, saved, sizeof(s_pal));
        nvs_close(n);
    }
    snprintf(s_dir, sizeof(s_dir), "/sdcard/puffs/sprites/%s", s_pal);
    char path[96];
    snprintf(path, sizeof(path), "%s/idle.bin", s_dir);
    FILE *f = fopen(path, "rb");
    if (!f) {
        ESP_LOGI(TAG, "no sprites at %s; using the drawn critter", s_dir);
        return false;
    }
    sprite_hdr_t h;
    bool ok = fread(&h, sizeof(h), 1, f) == 1 && !memcmp(h.magic, "PSPR", 4) && (h.version == 1 || h.version == 2) && h.format == 0 &&
              h.w > 0 && h.w <= 466 && h.h > 0 && h.h <= 466;
    fclose(f);
    if (!ok) {
        ESP_LOGW(TAG, "%s is not a Puffs sprite file", path);
        return false;
    }
    s_w = h.w;
    s_h = h.h;
    for (int i = 0; i < 2; i++) {
        s_buf[i] = heap_caps_malloc((size_t)s_w * s_h * 2, MALLOC_CAP_SPIRAM);
        if (!s_buf[i]) return false;
        memset(s_buf[i], 0, (size_t)s_w * s_h * 2);
        s_dsc[i] = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = s_w, .h = s_h, .stride = s_w * 2 },
            .data_size = (uint32_t)s_w * s_h * 2,
            .data = s_buf[i],
        };
    }
    s_img = img;
    s_active = true;
    xTaskCreatePinnedToCoreWithCaps(player_task, "sprites", 4096, NULL, 4, NULL, 1, MALLOC_CAP_SPIRAM);
    ESP_LOGI(TAG, "playing %s (%dx%d)", s_dir, s_w, s_h);
    return true;
}

bool sprites_active(void) { return s_active; }
int sprites_frame_w(void) { return s_w; }
void sprites_set_mirror(lv_obj_t *img)
{
    for (int m = 0; m < 2; m++)
        if (!s_mirror[m] || s_mirror[m] == img) {
            s_mirror[m] = img;
            if (s_dsc[0].data) lv_image_set_src(img, &s_dsc[0]);   // a still frame until the next one
            return;
        }
}
void sprites_pause(bool on) { if (s_paused != on) ESP_LOGI(TAG, "%s", on ? "paused for recording" : "resumed"); s_paused = on; }
void sprites_set_state(sprite_state_t st) { if (st < SPR_COUNT) s_want = st; }
