// sprites.c: Hi-fi character sprites, streamed from the microSD card.
// (the header, sprites.h, describes how it is used)
#include "pwrsleep.h"
#include "haptic.h"
#include "ui_micro.h"
#include "esp_system.h"
#include <fcntl.h>
#include "nvs.h"
#include <math.h>
#include "sprites.h"
#include "bigbuf.h"
#include "mem_note.h"
#include "voicechat_logic.h"   // vc_still_frame
#include "lock_fair_logic.h"
#include "esp_random.h"
#include <sys/stat.h>
#include "vplay.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop (pal re-size)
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
#include "pals_logic.h"
#include "ui_status.h"   // UI_HOME_*: the status row and the pal under it
#include "watch.h"
#include "nav.h"
#include "micro_anim.h"
#include "voicechat.h"
#include "voicechat_pal.h"   // vcpal_busy: logged when a face won't open
#include <errno.h>
#include "perf.h"
#include "use_log.h"
#include "iram_logic.h"

static const char *TAG = "sprites";
// Card reads go through a small internal DMA buffer (multi-sector reads).
// With Wi-Fi (milestone 4+) internal RAM is for the radio: 8 KB, not 16 KB.
// Measured: 16 KB 70 ms/frame, none 76 ms/frame, so little is lost.
#if CONFIG_PUFFS_MILESTONE >= 4
#define BOUNCE_BYTES 8192
#else
#define BOUNCE_BYTES 16384
#endif
static const char *NAMES[SPR_COUNT] = { "idle", "listening", "thinking", "talking", "sleep", "wake" };

typedef struct __attribute__((packed)) {
    char magic[4];
    uint8_t version, format;
    uint16_t w, h, frames, loop_ms;
} sprite_hdr_t;

static lv_obj_t *s_img, *s_mirror[2];
static volatile sprite_state_t s_want = SPR_IDLE;
static volatile bool s_paused;
static volatile bool s_close_req, s_closed;   // a pal folder is about to be swapped
static volatile uint16_t s_hold;   // UI motion in progress (bit per reason; 256: Voice chat beta)
static bool s_active;
static uint16_t s_w, s_h;
static uint8_t *s_buf[2];               // double buffer in PSRAM
static lv_image_dsc_t s_dsc[2];
static char s_dir[64];

static volatile bool s_low_color;
void sprites_set_low_color(bool on) { s_low_color = on; }
static volatile bool s_light_vid;
static volatile bool s_reopen;
// One routine for every face switch: the face
// asked for is opened, its first frame drawn and shown on home AND on every mirror (the UI v2 home face), even while
// a hold would skip frames. The old picture stays until then and the swap is one draw; a failed load keeps the old face.
static volatile bool s_face_new;      // sprites_set_pal asked for a face; the player hasn't shown its first frame
static int64_t s_face_new_at;
static bool s_face_late_logged;
#define PAL_RESIZE_TRIES 10   // ~3 s of retries before a new size gives up
static char s_face_note[160];   // the last face switch, for the battery log (sprites_face_note_take)
static volatile bool s_face_note_new, s_face_failed;
static volatile int s_resize_w, s_resize_h;   // a pal of another size: the player re-sizes (sprites_set_pal)
void sprites_set_light(bool on)
{
    if (on != s_light_vid) { s_light_vid = on; s_reopen = true; }
}

static FILE *open_file_wh(const char *name, sprite_hdr_t *h, int w, int hh);
#define open_file(name, h) open_file_wh(name, h, s_w, s_h)
static int s_open_err;          // why the last open failed: errno, or -1 a bad header / another size
static char s_open_why[48];

// The file a state plays from in this pal's folder. Six-row sets have each
// row by name; older 12-row sets have no talking.bin, and their laptop pose
// is working.bin ("thinking" there is the looking-up pose).
static const char *state_file(sprite_state_t st)
{
    static char dir[64];
    static bool six, has_working;
    if (strcmp(dir, s_dir)) {
        strlcpy(dir, s_dir, sizeof(dir));
        char path[96];
        struct stat sb;
        snprintf(path, sizeof(path), "%s/talking.bin", s_dir);
        six = stat(path, &sb) == 0;
        snprintf(path, sizeof(path), "%s/working.bin", s_dir);
        has_working = stat(path, &sb) == 0;
        ESP_LOGI(TAG, "%s: %s set", s_dir, six ? "six-row" : "older 12-row");
    }
    if (!six && st == SPR_THINKING && has_working) return "working";
    if (!six && st == SPR_TALKING) return "idle";
    return NAMES[st];
}

static FILE *open_state_wh(sprite_state_t st, sprite_hdr_t *h, int w, int hh)
{
    if (st == SPR_SLEEP && s_low_color) {
        FILE *f = open_file_wh("sleep8", h, w, hh);
        if (f) return f;
    }
    return open_file_wh(state_file(st), h, w, hh);
}
#define open_state(st, h) open_state_wh(st, h, s_w, s_h)

static FILE *open_file_wh(const char *name, sprite_hdr_t *h, int w, int hh)
{
    char path[96];
    snprintf(path, sizeof(path), "%s/%s.bin", s_dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) {
        s_open_err = errno;
        snprintf(s_open_why, sizeof(s_open_why), "%s: errno %d", name, errno);
        return NULL;
    }
    size_t got = fread(h, sizeof(*h), 1, f);
    if (got != 1 || memcmp(h->magic, "PSPR", 4) || (h->version != 1 && h->version != 2) || h->format != 0 ||
        h->w != w || h->h != hh || h->frames == 0) {
        ESP_LOGW(TAG, "%s: bad header or size differs from idle.bin", path);
        s_open_err = -1;
        if (got != 1) snprintf(s_open_why, sizeof(s_open_why), "%s: header unread, errno %d", name, errno);
        else snprintf(s_open_why, sizeof(s_open_why), "%s: %dx%d, wanted %dx%d", name, h->w, h->h, w, hh);
        fclose(f);
        return NULL;
    }
    return f;
}

static void face_open_log(const char *what);   // below: s_pal is declared later
static uint8_t *stage_make(void);              // below: the read stage, making room if it must

static int64_t loop_read_us, n_loop_read;
static size_t read_all_b(int fd, uint8_t *dst, size_t n, bool use_bounce);
#define read_all(fd, dst, n) read_all_b(fd, dst, n, true)   // player task only
static uint8_t *bounce;                     // internal DMA buffer for card reads
static uint8_t *s_stage;                    // version 2: STAGE_BYTES of a packed frame at a time, as read from the card
// The whole packed frame (283 KB in one piece) didn't fit after camera videos, drawings and alert pulls left
// PSRAM in pieces (largest 240 KB; no face for 195 s). Frames are rows, so they unpack through this much, refilled,
// and it's kept for good (never given to the camera player)
#define STAGE_BYTES (32 * 1024)

// Read n bytes through the internal bounce buffer (reading straight into
// PSRAM makes the SD driver fetch one 512-byte sector at a time).
static volatile bool s_lean;   // listening on home: the pal moves, but card reads leave internal RAM to Wi-Fi
static volatile uint32_t s_rd_n, s_rd_max_ms, s_rd_kb;   // the face's card reads since the last batlog line
static volatile int s_rd_now;   // a card read under way
bool sprites_reading(void) { return s_rd_now > 0; }
static size_t read_all_inner(int fd, uint8_t *dst, size_t n, bool use_bounce);
static size_t read_all_b(int fd, uint8_t *dst, size_t n, bool use_bounce)
{
    int64_t t = esp_timer_get_time();
    s_rd_now++;
    size_t got = read_all_inner(fd, dst, n, use_bounce);
    s_rd_now--;
    uint32_t ms = (uint32_t)((esp_timer_get_time() - t) / 1000);
    s_rd_n++;
    s_rd_kb += got / 1024;
    if (ms > s_rd_max_ms) s_rd_max_ms = ms;
    return got;
}
bool sprites_read_stats_take(unsigned *reads, unsigned *slowest_ms, unsigned *kb)
{
    if (!s_rd_n) return false;
    *reads = s_rd_n; *slowest_ms = s_rd_max_ms; *kb = s_rd_kb;
    s_rd_n = 0; s_rd_max_ms = 0; s_rd_kb = 0;
    return true;
}
static size_t read_all_inner(int fd, uint8_t *dst, size_t n, bool use_bounce)
{
    if (!use_bounce || s_lean) return read(fd, dst, n);   // other tasks: the player may free the bounce buffer
    // taken only with IRAM_BOUNCE_FLOOR left over (22 Dec 11:21 AM: each "pal: back" after the camera player took
    // these 8 KB again, with a call closing and the JPEG decoder open; internal fell to 6 KB). Without: straight in
    if (!bounce && iram_room(heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                             BOUNCE_BYTES, IRAM_BOUNCE_FLOOR))
        bounce = heap_caps_malloc(BOUNCE_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!bounce) return read(fd, dst, n);
    size_t got = 0;
    ssize_t k;
    while (got < n && (k = read(fd, bounce, n - got < BOUNCE_BYTES ? n - got : BOUNCE_BYTES)) > 0) {
        memcpy(dst + got, bounce, k);
        got += k;
    }
    return got;
}

// The idle loop plays most of the time, so when PSRAM has room it is read
// once into memory and played from there: no card reads, so no hitches while
// the card is busy (syncing, recording). Kept only with PSRAM_KEEP_FREE left
// over for Wi-Fi, chat and the rest; otherwise idle streams as before.
#define PSRAM_KEEP_FREE (1536 * 1024)
static char s_pal[16];          // the chosen pal (see "pals" below)
static char s_prev_pal[16];     // the pal before a size switch (its frames are rebuilt if the new ones don't fit)
static uint16_t s_prev_w, s_prev_h;
static uint8_t *s_idle_mem;     // the whole idle .bin, header included
static size_t s_idle_size, s_idle_pos;
static char s_idle_pal[16];
static bool s_from_mem;         // this loop reads from s_idle_mem

static void idle_cache_drop(void)
{
    heap_caps_free(s_idle_mem);
    s_idle_mem = NULL;
    s_idle_size = 0;
    s_idle_pal[0] = 0;
    s_from_mem = false;
}

static void idle_cache_try(int fd, const char *pal)
{
    if (s_idle_mem && !strcmp(s_idle_pal, pal)) return;
    idle_cache_drop();
    off_t size = lseek(fd, 0, SEEK_END);
    size_t psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (size <= 0 || (size_t)size + PSRAM_KEEP_FREE > psram) {
        ESP_LOGI(TAG, "idle: %u KB, PSRAM free %u KB: streaming from the card", (unsigned)(size / 1024), (unsigned)(psram / 1024));
        return;
    }
    uint8_t *m = heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
    lseek(fd, 0, SEEK_SET);
    if (m && read_all(fd, m, size) == (size_t)size) {
        s_idle_mem = m;
        s_idle_size = size;
        strlcpy(s_idle_pal, pal, sizeof(s_idle_pal));
        ESP_LOGI(TAG, "idle: %u KB kept in PSRAM (%u KB left)", (unsigned)(size / 1024),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    } else {
        heap_caps_free(m);
    }
}

// a frame's bytes: from memory for a cached idle loop, else from the card
static size_t src_read(int fd, void *dst, size_t n)
{
    if (!s_from_mem) return read_all(fd, dst, n);
    if (s_idle_pos + n > s_idle_size) n = s_idle_size - s_idle_pos;
    memcpy(dst, s_idle_mem + s_idle_pos, n);
    s_idle_pos += n;
    return n;
}

// Version 2 frames are row-trimmed: per row, u16 first x and u16 count, then
// that many RGB565 pixels; everything else is black (pixels off). A frame is
// u32 byte count + rows. About 40% of a full frame, so it reads faster.
static uint16_t *s_span[2];   // per frame buffer, per row: [x0, x1) last drawn there

static bool unpack_rows(const uint8_t *p, size_t len, int slot, uint16_t w, uint16_t h);
static size_t read_all_fn(int fd, void *dst, size_t n) { return read_all_b(fd, dst, n, true); }   // (read_all is a macro)
// One packed frame of len bytes, read through s_stage (STAGE_BYTES) a piece at a time and unpacked as it comes
typedef size_t (*stage_read_t)(int fd, void *dst, size_t n);
static bool unpack_stream(stage_read_t rd, int fd, uint32_t len, int slot, uint16_t w, uint16_t h)
{
    uint8_t *b = s_stage, *dst = s_buf[slot];
    uint16_t *span = s_span[slot];
    size_t have = 0, pos = 0;
    uint32_t left = len;
    if (!b || !dst || !span || (size_t)w * 2 + 4 > STAGE_BYTES) return false;
    for (uint16_t y = 0; y < h; y++) {
        for (int k = 0; k < 2; k++) {  // the row's 4-byte head, then its pixels: each whole in the stage
            size_t need = k == 0 ? 4 : (size_t)(b[pos + 2] | b[pos + 3] << 8) * 2 + 4;
            if (have - pos < need) {
                size_t rem = have - pos;
                memmove(b, b + pos, rem);
                pos = 0;
                have = rem;
                size_t want = STAGE_BYTES - rem < left ? STAGE_BYTES - rem : left;
                if (want && rd(fd, b + have, want) != want) return false;
                have += want;
                left -= want;
                if (have < need) return false;
            }
        }
        const uint8_t *p = b + pos;
        uint16_t x0 = p[0] | p[1] << 8, n = p[2] | p[3] << 8;
        if (x0 + n > w) return false;
        p += 4;
        uint8_t *row = dst + (size_t)y * w * 2;
        uint16_t o0 = span[2 * y], o1 = span[2 * y + 1], x1 = x0 + n;
        if (n == 0) x0 = x1 = o0;
        if (o0 < x0) memset(row + o0 * 2, 0, ((o1 < x0 ? o1 : x0) - o0) * 2);
        if (o1 > x1) { uint16_t a = o0 > x1 ? o0 : x1; memset(row + a * 2, 0, (o1 - a) * 2); }
        memcpy(row + x0 * 2, p, n * 2);
        span[2 * y] = n ? x0 : 0;
        span[2 * y + 1] = n ? x1 : 0;
        pos += 4 + (size_t)n * 2;
    }
    return left == 0 && pos == have;   // exactly the frame: the next one starts where this ended
}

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

// A one-loop face has no sleep row (owner, 23 Dec 9:03 AM: one version, no mood copies): sleep
// plays idle at 45%, what sprites_to_sd.py used to write as sleep.bin. Only the lit spans.
static void dim_spans(int slot, uint16_t w, uint16_t h)
{
    uint16_t *span = s_span[slot], *px = (uint16_t *)s_buf[slot];
    if (!span || !px) return;
    for (uint16_t y = 0; y < h; y++)
        for (uint16_t x = span[2 * y]; x < span[2 * y + 1] && x < w; x++) {
            uint16_t v = px[(size_t)y * w + x];
            px[(size_t)y * w + x] = (uint16_t)(((((v >> 11) & 31) * 115 >> 8) << 11) |
                                               ((((v >> 5) & 63) * 115 >> 8) << 5) | ((v & 31) * 115 >> 8));
        }
}

// The pal's bottom edge (owner, 11 Dec 6:28: thin bright lines under the fox, one
// under the monster's feet). The frames end in a flat cut that moves 350-355 px
// from frame to frame, so its last rows flick on and off; a stray row or two
// can also sit apart under the feet. After each frame: drop a small island of
// rows (4 or fewer) sitting under a gap, then fade the last BOTTOM_FADE rows of
// the body to black, so there is no hard edge left to flicker.
#define BOTTOM_FADE 16
static void bottom_clean(int slot, uint16_t w, uint16_t h)
{
    uint16_t *span = s_span[slot];
    uint16_t *px = (uint16_t *)s_buf[slot];
    if (!span || !px) return;
    #define LIT(y) (span[2 * (y) + 1] > span[2 * (y)])
    int b = h - 1;
    while (b >= 0 && !LIT(b)) b--;
    if (b < 0) return;
    int a = b;
    while (a > 0 && LIT(a - 1)) a--;
    if (b - a + 1 <= 4 && a >= 3 && !LIT(a - 1) && !LIT(a - 2)) {   // an island under a gap
        int above = a - 1;
        while (above >= 0 && !LIT(above)) above--;
        if (above >= 0) {
            for (int y = a; y <= b; y++) {
                memset(px + (size_t)y * w + span[2 * y], 0, (span[2 * y + 1] - span[2 * y]) * 2);
                span[2 * y] = span[2 * y + 1] = 0;
            }
            b = above;
        }
    }
    for (int i = 0; i < BOTTOM_FADE && b - i >= 0; i++) {   // i = 0 is the last row: darkest
        int y = b - i, k = (i + 1) * 256 / (BOTTOM_FADE + 1);
        if (!LIT(y)) continue;
        uint16_t *row = px + (size_t)y * w;
        for (int x = span[2 * y]; x < span[2 * y + 1]; x++) {
            uint16_t c = row[x];
            row[x] = (uint16_t)(((((c >> 11) * k) >> 8) << 11) | (((((c >> 5) & 63) * k) >> 8) << 5) | (((c & 31) * k) >> 8));
        }
    }
    #undef LIT
}

static volatile int64_t s_hold_since;
void sprites_hold(uint16_t bit, bool on)
{
    // every set restarts the clock: a drag re-sets its hold on each move, and
    // a slide hold set while a cover hold is already on must not count from
    // when the cover went on (it expired at once and the pal kept decoding
    // under every slide: 45-55 ms frames instead of ~12)
    if (on) { s_hold_since = esp_timer_get_time(); s_hold |= bit; }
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

// ------------------------------------------------------------ voice arc
//
// Listening (iOS redesign 02, owner approved 12 Dec 10:12 PM): a slim purple band on the rim
// running the full 10 to 2 o'clock across the top, round ends, 25 short white equaliser bars
// inside it with their own shadows, and the soft drop shadow under the band. Still the only
// listening signal. Everything is plain pixel writes.
// (was, 9 Dec: a 54 px band at the top right, 22..72 degrees, seven fat dots)
// Without the background (person, 17 Dec, micro-animation #10): no band and no shadow any more,
// the 25 bars alone, in the system purple, straight on black. They unfurl from 12 o'clock to
// their full span with a slight overshoot when listening starts (~260 ms) and pull back in to
// 12 o'clock when it stops (~200 ms). V_BAND stays as the strip the bars live in.
#define V_A0      (30.0f * (float)M_PI / 180.0f)    // 2 o'clock
#define V_A1      (150.0f * (float)M_PI / 180.0f)   // 10 o'clock
#define V_BAND    40        // the strip the bars live in, px (was 30; 17 Dec 7:05 PM: "taller and thicker")
#define V_INSET   0         // its outer edge on the glass's edge (was 4: the bars reach 0.5 px from it)
#define V_BARS    13        // level history (the newest drives the bars)
#define V_FAT     25        // short equaliser bars across the band
#define V_BAR_EDGE 0.5f     // px the bars keep inside the strip (was 2, then 1)
#define V_BAR_W    12.0f    // bar width, px, square ends (was 7.5 with round ends; 17 Dec 9:58 PM: "thick bars, right angles")
#define V_BAR_MIN  14.0f    // a quiet bar's length, px (was a 5 x 6 dot)
#define V_ROW_Y    45.0f    // the status row's top on home (avatar.c: the % and the 48 px badge, y 45..93; was 40..88 until 19 Dec)
_Static_assert(45 == UI_HOME_ROW_MID - UI_HOME_BADGE_D / 2, "V_ROW_Y: the status row's top");
#define V_ROW_HALF 71.0f    // its half-width with the badge (130 px) and half a bar: bars above it
                            // stop at y 40 so the longer bars never touch the % or the badge
#define V_BAR_GAIN 1.3f     // the voice lifts the bars 30% more (owner, 13 Dec 2:20 PM)
#define V_BAR_SPAN (108.0f * (float)M_PI / 180.0f)   // the bars run 54 degrees either side of 12
#define V_MIC_K   1.08f     // (the mic glyph, still used by buttons)
static volatile bool s_voice_on;
static float s_vo_span = 1;              // how far the bars have unfurled (micro_anim.h, #10)
static int64_t s_vo_on_us, s_vo_off_us;  // when listening started / stopped (0: not retracting)
static float s_vo_span_off;              // the span when it stopped: the retract starts there
static uint8_t s_vhist[V_BARS];          // newest first, 0..255
static volatile int s_vhead;

typedef struct { uint16_t *px; uint8_t *a; int w, h; } vtarget_t;

static inline void vput_span(const vtarget_t *t, int y, int x0, int x1, uint16_t c)
{
    if (y < 0 || y >= t->h) return;
    if (x0 < 0) x0 = 0;
    if (x1 > t->w) x1 = t->w;
    if (x0 >= x1) return;
    uint16_t *row = t->px + (size_t)y * t->w;
    for (int x = x0; x < x1; x++) row[x] = c;
    if (t->a) memset(t->a + (size_t)y * t->w + x0, 0xFF, x1 - x0);
}

// A bar: a rectangle hw either side of the radius at angle (ca, sa), from r0 to r1 out from (cx, cy),
// with square ends (17 Dec 9:58 PM), anti-aliased (18 Dec: "super jagged ... high resolution"). Each
// pixel near the bar gets the share of it the bar covers, from its centre's distance to the four
// edges at sub-pixel precision: so the slanted sides, the flat ends and a bar's length as it moves
// are all smooth. Only the pixels within a pixel of the bar are visited (its row-by-row span, 1 px wider).
static void vbar(const vtarget_t *t, float cx, float cy, float ca, float sa, float r0, float r1, float hw, uint16_t c)
{
    const float g0 = r0 - 1, g1 = r1 + 1, gw = hw + 1;   // the bar grown by a pixel: every partial pixel
    const float px = sa * gw, py = ca * gw;              // across the bar, in screen x / y (y down)
    const float X[4] = { cx + g0 * ca - px, cx + g1 * ca - px, cx + g1 * ca + px, cx + g0 * ca + px };
    const float Y[4] = { cy - g0 * sa - py, cy - g1 * sa - py, cy - g1 * sa + py, cy - g0 * sa + py };
    float ymin = Y[0], ymax = Y[0];
    for (int k = 1; k < 4; k++) { ymin = fminf(ymin, Y[k]); ymax = fmaxf(ymax, Y[k]); }
    int y0 = (int)floorf(ymin), y1 = (int)ceilf(ymax);
    if (y0 < 0) y0 = 0;
    if (y1 > t->h - 1) y1 = t->h - 1;
    for (int y = y0; y <= y1; y++) {
        float yc = y + 0.5f, xl = 1e9f, xr = -1e9f;
        for (int k = 0; k < 4; k++) {
            int j = (k + 1) & 3;
            if ((Y[k] <= yc) == (Y[j] <= yc)) continue;   // this edge doesn't cross the row
            float x = X[k] + (yc - Y[k]) * (X[j] - X[k]) / (Y[j] - Y[k]);
            xl = fminf(xl, x);
            xr = fmaxf(xr, x);
        }
        if (xl > xr) continue;
        int xa = (int)floorf(xl), xb = (int)ceilf(xr);
        if (xa < 0) xa = 0;
        if (xb > t->w - 1) xb = t->w - 1;
        float dy = yc - cy;
        uint16_t *row = t->px + (size_t)y * t->w;
        uint8_t *arow = t->a ? t->a + (size_t)y * t->w : NULL;
        for (int x = xa; x <= xb; x++) {
            float dx = x + 0.5f - cx;
            float along = dx * ca - dy * sa, across = fabsf(dx * sa + dy * ca);
            float kw = hw + 0.5f - across, k0 = along - r0 + 0.5f, k1 = r1 + 0.5f - along;
            if (kw <= 0 || k0 <= 0 || k1 <= 0) continue;
            float cov = (kw < 1 ? kw : 1) * (k0 < 1 ? k0 : 1) * (k1 < 1 ? k1 : 1);
            uint8_t a8 = (uint8_t)(cov * 255.0f + 0.5f);
            if (!arow) { if (cov >= 0.5f) row[x] = c; continue; }   // no alpha: the old hard edge
            if (a8 > arow[x]) { arow[x] = a8; row[x] = c; }        // purple, as much of it as the bar covers
        }
    }
}

// The mic glyph, white on the badge: a capsule, the U-shaped holder, a stem and a foot.
static void vmic_s(const vtarget_t *t, float cx, float cy, uint16_t white, float scale)
{
    const float k = 1.0f / scale;
    int ext = (int)(16.0f * scale) + 2;
    for (int y = (int)cy - ext; y <= (int)cy + ext; y++) {
        float dy = (y + 0.5f - cy) * k;
        int x0 = -1, x1 = -1;
        for (int x = (int)cx - ext; x <= (int)cx + ext; x++) {
            float dx = (x + 0.5f - cx) * k;
            bool on = false;
            // capsule: 10 x 17, centred 4 px above the middle
            float cyy = dy + 4.0f, ady = fabsf(cyy) > 3.5f ? fabsf(cyy) - 3.5f : 0;
            if (dx * dx + ady * ady <= 25.0f) on = true;
            // holder: a ring 8.5..10.5 px round the capsule's lower half
            float rr = dx * dx + (dy + 1.0f) * (dy + 1.0f);
            if (dy + 1.0f >= 0 && rr >= 72.0f && rr <= 110.0f) on = true;
            if (fabsf(dx) <= 1.2f && dy >= 9.0f && dy <= 13.0f) on = true;     // stem
            if (fabsf(dx) <= 5.5f && dy >= 12.0f && dy <= 14.5f) on = true;    // foot
            if (on) { if (x0 < 0) x0 = x; x1 = x + 1; }
            else if (x0 >= 0) { vput_span(t, y, x0, x1, white); x0 = -1; }
        }
        if (x0 >= 0) vput_span(t, y, x0, x1, white);
    }
}

static void vmic(const vtarget_t *t, float cx, float cy, uint16_t white) { vmic_s(t, cx, cy, white, V_MIC_K); }

// The same mic glyph alone, white on clear, for buttons (RGB565A8, size x size)
void sprites_mic_glyph_render(uint16_t *rgb, uint8_t *alpha, int size, float scale)
{
    memset(alpha, 0, (size_t)size * size);
    vtarget_t t = { rgb, alpha, size, size };
    vmic_s(&t, size / 2.0f, size / 2.0f + scale, 0xFFFF, scale);
}

// cx, cy, R: the circle in the target's own pixels (R = outer edge of the band)
static void voice_draw(const vtarget_t *t, float cx, float cy, float R)
{
    uint16_t purple = lv_color_to_u16(lv_color_hex(SPRITES_VOICE_RGB));
    float ri = R - V_BAND, rm = R - V_BAND / 2.0f;
    // short radial bars inside the band, each a spring chasing the voice level with its
    // own weight (the mockup's resting shape: low at the ends, tallest near the middle).
    // Calm, as since 10 Dec (owner: "a bit extreme and super reactive"): the level goes
    // through an envelope (60 ms attack, 200 ms release), the springs are nearly critically
    // damped, the wiggle is small and slow.
    static float pos[V_FAT], vel[V_FAT], env;
    static int64_t last_us;
    static const uint8_t shape[V_FAT] = { 3, 5, 8, 6, 10, 14, 9, 12, 16, 11, 7, 13, 17, 12, 8, 15, 10, 6, 11, 14, 9, 5, 7, 4, 3 };
    int64_t now = esp_timer_get_time();
    float dt = last_us ? (now - last_us) / 1e6f : 0.03f;
    last_us = now;
    if (dt > 0.05f) dt = 0.05f;
    float raw = s_vhist[s_vhead] / 255.0f;
    env += (raw - env) * (1.0f - expf(-dt / (raw > env ? 0.06f : 0.20f)));
    float lvl = env;
    float hw = V_BAR_W / 2.0f;                            // half a bar's width; square ends: a bar is 2 hl long
    float bar_hl[V_FAT];
    // taller (owner, 13 Dec 2:20 PM: "equalizer bars need to be taller"): 1 px from the band's
    // edge (was 2) and the voice lifts them 30% more of the way
    float maxhl = V_BAND / 2.0f - V_BAR_EDGE;             // stays inside the band
    for (int i = 0; i < V_FAT; i++) {
        float weight = 0.35f + 0.65f * shape[i] / 17.0f;
        float wig = 0.07f * sinf(now / 1e6f * (3.5f + 0.37f * i) + i);   // a gentle sway
        float target = lvl * weight * V_BAR_GAIN + (lvl > 0.05f ? wig : 0);
        if (target < 0) target = 0;
        for (float left = dt; left > 0; left -= 0.004f) {
            float h = left < 0.004f ? left : 0.004f;
            vel[i] += (-420.0f * (pos[i] - target) - 34.0f * vel[i]) * h;   // ~0.83 of critical damping
            pos[i] += vel[i] * h;
        }
        float p = pos[i] < 0 ? 0 : pos[i] > 1.15f ? 1.15f : pos[i];
        float minhl = V_BAR_MIN / 2.0f;                    // a short bar at rest
        bar_hl[i] = minhl + p * (maxhl - minhl) / 1.15f;
    }
    // the bars, purple on black (17 Dec: no band, no shadow), spread over s_vo_span of their
    // span either side of 12 o'clock (0: all at 12, 1: 10 to 2, a little more while it overshoots)
    for (int i = 0; i < V_FAT; i++) {
        float a = (float)M_PI / 2 + (V_BAR_SPAN / 2 - V_BAR_SPAN * i / (V_FAT - 1.0f)) * s_vo_span;   // left to right
        float ca = cosf(a), sa = sinf(a), hl = bar_hl[i];
        // keep the bar V_BAR_EDGE px inside the strip (its outer corners inside the glass), and
        // above the status row where it would reach it (the inner end's lower corner on y V_ROW_Y)
        float rlo = ri + V_BAR_EDGE, rhi = sqrtf((R - V_BAR_EDGE) * (R - V_BAR_EDGE) - hw * hw);
        if (fabsf(rlo * ca) < V_ROW_HALF && sa > 0.1f) rlo = fmaxf(rlo, (233.0f - V_ROW_Y + hw * fabsf(ca)) / sa);
        float r0 = fmaxf(rm - hl, rlo), r1 = fminf(rm + hl, rhi);
        if (r1 - r0 < 2) r0 = r1 - 2;   // squeezed: a sliver at the rim
        vbar(t, cx, cy, ca, sa, r0, r1, hw, purple);
    }
    // no mic badge any more: the arc alone says it's listening (owner, 9 Dec, layout B)
    (void)vmic;
}

// The arc as one image on the top layer, across the top of the rim, redrawn ~30 times a
// second while listening. 402 x 136 RGB565A8 (~160 KB in PSRAM; 398 x 134 with the 7.5 px round
// bars, 446 x 172 with the band and its shadow): the 12 px square bars' lowest corners reach
// y ~135 and their outer corners x ~33 at the unfurl's ~6% overshoot.
#define VO_X 32
#define VO_Y 0
#define VO_W (466 - 2 * VO_X)
#define VO_H 136
static lv_obj_t *s_vo;
static uint8_t *s_vo_buf;
static lv_image_dsc_t s_vo_dsc;
static void voice_tick(lv_timer_t *tm)
{
    (void)tm;
    if (!s_vo) return;
    // home only: over a card, a draft or the chat it covered their own mic and words (owner, 9 Dec)
    // only while it's listening, on every screen (home, Chat, drafts, Watching)
    // home and Chat; drafts and cards have their own pulsing mic at the bottom
    // and never Watching's own listening: swiping home from a draft mid-answer
    // flashed the arc for a moment (owner, 9 Dec)
    int64_t now = esp_timer_get_time();
    int off_ms = s_vo_off_us ? (int)((now - s_vo_off_us) / 1000) : MA_RETRACT_MS;
    bool retracting = !s_voice_on && off_ms < MA_RETRACT_MS;   // pulling back in after it stopped
    // Voice chat (beta): the strip is the listening signal, no arc (voicechat.c)
    if ((!s_voice_on && !retracting) || watch_active() || watch_listening() || !(nav_on_home() || nav_chat_open()) || voicechat_on()) {
        if (!lv_obj_has_flag(s_vo, LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(s_vo, LV_OBJ_FLAG_HIDDEN);
        if (!retracting) s_vo_off_us = 0;
        // the 160 KB picture only while it shows (memory audit 19 Dec): hidden, it is never drawn
        if (!retracting && s_vo_buf) { heap_caps_free(s_vo_buf); s_vo_buf = NULL; s_vo_dsc.data = NULL; }
        return;
    }
    if (!s_vo_buf) {   // listening again: the picture back (a millisecond); no room, no arc this time
        s_vo_buf = heap_caps_calloc(1, VO_W * VO_H * 3, MALLOC_CAP_SPIRAM);
        if (!s_vo_buf) return;
        s_vo_dsc.data = s_vo_buf;
        lv_image_set_src(s_vo, &s_vo_dsc);
    }
    s_vo_span = s_voice_on ? ma_unfurl((int)((now - s_vo_on_us) / 1000)) : s_vo_span_off * ma_retract(off_ms);
    sprites_voice_render((uint16_t *)s_vo_buf, s_vo_buf + VO_W * VO_H * 2, VO_W, VO_H, VO_X, VO_Y);
    lv_obj_remove_flag(s_vo, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(s_vo);
}
static void voice_overlay_make(void)
{
    if (s_vo) return;
    s_vo_dsc = (lv_image_dsc_t){   // its picture is taken while listening only (voice_tick)
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, .w = VO_W, .h = VO_H, .stride = VO_W * 2 },
        .data_size = VO_W * VO_H * 3,
        .data = NULL,
    };
    bsp_display_lock(-1);
    s_vo = lv_image_create(lv_layer_top());
    lv_obj_remove_flag(s_vo, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(s_vo, VO_W, VO_H);   // its source is set with the picture, while listening
    lv_obj_set_pos(s_vo, VO_X, VO_Y);
    lv_obj_add_flag(s_vo, LV_OBJ_FLAG_HIDDEN);
    lv_timer_create(voice_tick, 33, NULL);
    bsp_display_unlock();
}

// ------------------------------------------------- single-loop pals
// A pal with one loop for every state (idle.bin and talking.bin the same
// pictures) gets its life from small moves instead (owner 9 Dec): a lift
// while listening, a bob while talking, a pop on wake. Only a translate:
// scaling a 380 px frame every tick would cost the frame rate.
static bool s_single;
static void single_check(void);
static void single_check(void)
{
    char a[96], b[96];
    snprintf(a, sizeof(a), "%s/idle.bin", s_dir);
    snprintf(b, sizeof(b), "%s/talking.bin", s_dir);
    FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
    s_single = false;
    if (fa && fb) {
        static uint8_t ba[2048], bb[2048];
        size_t na = fread(ba, 1, sizeof(ba), fa), nb = fread(bb, 1, sizeof(bb), fb);
        s_single = na == nb && na > 64 && !memcmp(ba, bb, na);
    }
    if (fa) fclose(fa);
    if (fb) fclose(fb);
    ESP_LOGI(TAG, "%s: %s", s_dir, s_single ? "one loop for every state: lift, bob and pop added" : "a row per state");
}
// Per-pal nudges, measured from their frames (9 Dec): Moss's head sits 10 px
// right of his frame's centre; the fox is 4 px left and his frames end 26 px
// above their bottom edge, so he moves down onto the screen's edge.
static int pal_dx(void) { return !strcmp(s_pal, "moss") ? -10 : !strcmp(s_pal, "fox") ? 4 : 0; }
static int s_push;   // px this pal sits lower so its head clears the alert badge by 5 px (measure_head, once per pal)
static int pal_dy_base(void) { return !strcmp(s_pal, "fox") ? 26 : 0; }
static int pal_dy(void) { return pal_dy_base() + s_push; }
static void single_tick(lv_timer_t *tm)
{
    (void)tm;
    // the tall busts stay on the bottom edge: if anything moved the picture,
    // put it back and say what it was (owner saw a gap under Moss, 9 Dec)
    if (s_img && s_h == 380) {
        int32_t want_x = (466 - s_w) / 2 + pal_dx(), want_y = 466 - s_h + pal_dy();
        int32_t x = lv_obj_get_x(s_img), y = lv_obj_get_y(s_img) - lv_obj_get_style_translate_y(s_img, 0), w = lv_obj_get_width(s_img), h = lv_obj_get_height(s_img);
        if (y != want_y || x != want_x || h != s_h || w != s_w) {
            ESP_LOGW(TAG, "picture was at %ld,%ld size %ldx%ld; back on the bottom edge", (long)x, (long)y, (long)w, (long)h);
            lv_obj_set_size(s_img, s_w, s_h);
            lv_obj_align(s_img, LV_ALIGN_BOTTOM_MID, want_x - (466 - s_w) / 2, pal_dy());
        }
    }
    static float y, vy;
    static sprite_state_t last = SPR_COUNT;
    if (!s_single || !s_img) {
        if (y != 0) { y = vy = 0; lv_obj_set_style_translate_y(s_img, 0, 0); }
        return;
    }
    sprite_state_t st = s_want;
    float t = esp_timer_get_time() / 1e6f, target = 0;
    if (st == SPR_LISTENING || st == SPR_THINKING) target = -6;   // perks up, held
    else if (st == SPR_TALKING) target = -2 - 4 * fabsf(sinf(t * 2.2f * (float)M_PI));   // a gentle bob
    if (st == SPR_WAKE && last != SPR_WAKE) vy = -260;   // a quick pop up
    last = st;
    // spring toward the target
    vy += (-90.0f * (y - target) - 12.0f * vy) * 0.033f;
    y += vy * 0.033f;
    int iy = (int)lroundf(y);
    if (iy != (int)lv_obj_get_style_translate_y(s_img, 0)) lv_obj_set_style_translate_y(s_img, iy, 0);
}

void sprites_voice_level(float level01)
{
    if (level01 < 0) level01 = 0;
    if (level01 > 1) level01 = 1;
    int h = (s_vhead + 1) % V_BARS;
    s_vhist[h] = (uint8_t)(level01 * 255);
    s_vhead = h;
}

void sprites_set_voice(bool on)
{
    if (s_voice_on == on) return;
    // the equalizer starts listening: Thinking (Experimental's two faint pulses), once, first, in the same
    // call, so buzz and arc land together (owner, 19 Dec 7:29 / 7:32 AM); every start, follow-ups too,
    // never on stop, never repeating; Strength 0: none
    // A tap that started it (the Messages mic) already buzzed: one tap, one buzz (owner, 20 Dec 1:49 PM)
    if (on && haptic_strength() > 0 && !ui_micro_tap_quiet()) haptic_play_named("thinking");
    if (!on) s_ov_reset = true;   // next frames clear whole rows (both buffers)
    else memset(s_vhist, 0, sizeof(s_vhist));
    // #10: unfurl from 12 o'clock on, pull back in from wherever it got to on off
    if (on) { s_vo_on_us = esp_timer_get_time(); s_vo_off_us = 0; s_vo_span = 0; }
    else { s_vo_off_us = esp_timer_get_time(); s_vo_span_off = s_vo_span; }
    s_voice_on = on;
}

// (no shadow any more, 17 Dec: the bars sit straight on black; it was a blurred band under the
// arc, made once per size, 10..13 Dec)
void sprites_voice_render(uint16_t *rgb, uint8_t *alpha, int w, int h, int ox, int oy)
{
    memset(alpha, 0, (size_t)w * h);   // clear: only the bars show
    vtarget_t t = { rgb, alpha, w, h };
    voice_draw(&t, 233.0f - ox, 233.0f - oy, 233.0f - V_INSET);
}

static void stamp_overlay(uint8_t *buf, int w, int h)
{
    // the voice arc is its own overlay now (voice_tick): on the glass's rim for any pal size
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

// ------------------------------------------------------- quick-ask stills
//
// While a quick ask runs on home (SPRITES_HOLD_TALK), Wi-Fi is busy and the
// card stays idle: the listening and thinking poses come from their first
// frames, loaded into PSRAM beforehand, and the voice bars move by stamping
// the shown frame again.
static uint8_t *load_still_file(const char *path, int *w, int *h, bool player);
static volatile bool s_lend;   // the Pals picker has the stills' PSRAM (sprites_lend_stills)
// The camera player covers everything (sprites_release_frames): the frames, the stage and the
// quick-ask stills go back to PSRAM while it plays, rebuilt from the card when it closes
static volatile bool s_rel_req;    // asked for by the camera player
static volatile bool s_rel_gone;   // the player task has let them go
// Rebuilt after the player: the pal's buffers are new (black). One frame is drawn at once, even under a cover or a
// hold, and before the quick-ask stills are read again (~870 KB from the card), so home never shows an empty pal
// (owner 20 Dec 12:34 PM: "my puffs disappeared and then it loaded, but it took some time")
static bool s_rebuilt_show;
static int64_t s_rel_back_at;
static uint8_t *s_talk_still[2];          // SPR_LISTENING, SPR_THINKING (the laptop "One sec", owner 9 Dec)
static char s_talk_still_dir[64];
static sprite_state_t s_still_shown = SPR_COUNT;

// The top-right of the pal's head, in its own frame (measured from the first
// idle frame), for the dozing Z's: they start there and rise up and right,
// whatever the pal's size and padding (owner, 9 Dec)
static int s_head_x = -1, s_head_y = -1;
// the picture where it belongs (display lock held): busts on the bottom edge, others in the middle,
// both s_push lower (no scaling: the pal just sits a few px lower, its body a little more past the glass)
static void pal_place(void)
{
    if (!s_img || !s_w) return;
    if (s_h == 380 || (s_w == 466 && s_h < 466)) lv_obj_align(s_img, LV_ALIGN_BOTTOM_MID, pal_dx(), pal_dy());   // a full-screen face kept as its lit rows sits on the bottom edge too
    else lv_obj_align(s_img, LV_ALIGN_CENTER, 0, s_push);
}
static void measure_head(void)
{
    char path[96];
    int w = 0, h = 0;
    snprintf(path, sizeof(path), "%s/idle.bin", s_dir);
    uint16_t *px = (uint16_t *)load_still_file(path, &w, &h, true);
    s_head_x = s_head_y = -1;
    if (!px) return;
    int top = -1, bottom = -1;
    for (int y = 0; y < h; y += 2)
        for (int x = 0; x < w; x += 2) {
            uint16_t c = px[y * w + x];
            if ((c >> 11) > 3 || ((c >> 5) & 63) > 7 || (c & 31) > 3) { if (top < 0) top = y; bottom = y; break; }
        }
    if (top >= 0) {
        int band = top + (bottom - top) / 4, right = -1;   // the head: the top quarter of the body
        for (int y = top; y <= band; y += 2)
            for (int x = w - 1; x > right; x -= 2) {
                uint16_t c = px[y * w + x];
                if ((c >> 11) > 3 || ((c >> 5) & 63) > 7 || (c & 31) > 3) { right = x; break; }
            }
        s_head_x = right;
        s_head_y = top;
    }
    heap_caps_free(px);
    ESP_LOGI(TAG, "%s: head's top right at %d,%d in the frame", s_dir, s_head_x, s_head_y);
    // once per pal: how far it moves down so its head starts UI_HOME_PAL_TOP_MIN or lower (19 Dec 7:28 AM)
    int push = s_head_y < 0 || !s_h ? 0 : pal_push_for(s_h, pal_dy_base(), s_head_y, UI_HOME_PAL_TOP_MIN);
    if (push != s_push) {
        s_push = push;
        ESP_LOGI(TAG, "%s: %d px lower, under the alert badge", s_dir, s_push);
        bsp_display_lock(-1);
        pal_place();
        bsp_display_unlock();
    }
}
bool sprites_head_corner(int *x, int *y)   // on the screen
{
    if (s_head_x < 0 || !s_w) return false;
    *x = (466 - s_w) / 2 + pal_dx() + s_head_x;
    *y = 466 - s_h + pal_dy() + s_head_y;
    return true;
}

static void load_talk_stills(void)
{
    if (s_lend || s_rel_req || !strcmp(s_talk_still_dir, s_dir)) return;   // this pal's are loaded (or lent)
    strlcpy(s_talk_still_dir, s_dir, sizeof(s_talk_still_dir));
    measure_head();
    static const sprite_state_t st[2] = { SPR_LISTENING, SPR_THINKING };
    for (int i = 0; i < 2; i++) {
        heap_caps_free(s_talk_still[i]);
        char path[96];
        int w = 0, h = 0;
        snprintf(path, sizeof(path), "%s/%s.bin", s_talk_still_dir, state_file(st[i]));
        s_talk_still[i] = load_still_file(path, &w, &h, true);
        if (s_talk_still[i] && (w != s_w || h != s_h)) {
            heap_caps_free(s_talk_still[i]);
            s_talk_still[i] = NULL;
        }
    }
    ESP_LOGI(TAG, "quick-ask stills: listening %s, laptop %s",
             s_talk_still[0] ? "yes" : "no", s_talk_still[1] ? "yes" : "no");
}

static void spans_full(int slot)   // the next unpack into this buffer clears whole rows
{
    for (int y = 0; s_span[slot] && y < s_h; y++) { s_span[slot][2 * y] = 0; s_span[slot][2 * y + 1] = s_w; }
}

// Redraw only what moved (16 Dec, speed): the pal's frames are full-screen pictures, and handing
// LVGL a new one redrew the whole screen every frame (home 14 fps while the pal moves, 32 still).
// The frame on screen is in the other buffer, so the rows that differ between the two give the box
// to redraw; outside a row's span both buffers are black, so comparing the spans' union is exact.
// The image keeps one descriptor (s_live) whose pixels are swapped in place: lv_image_set_src
// always redraws all of it. Anything unusual (scaled, another picture shown, first frame) redraws all.
static lv_image_dsc_t s_live;
static int s_live_slot = -1;

static bool changed_box(int slot, lv_area_t *box)   // false: nothing changed
{
    const uint16_t *nw = (const uint16_t *)s_buf[slot], *od = (const uint16_t *)s_buf[slot ^ 1];
    const uint16_t *sn = s_span[slot], *so = s_span[slot ^ 1];
    int x0 = s_w, x1 = 0, y0 = s_h, y1 = -1;
    for (int y = 0; y < s_h; y++) {
        int a0 = sn[2 * y], a1 = sn[2 * y + 1], b0 = so[2 * y], b1 = so[2 * y + 1];
        if (a1 <= a0 && b1 <= b0) continue;   // black in both
        int u0 = a1 <= a0 ? b0 : b1 <= b0 ? a0 : (a0 < b0 ? a0 : b0);
        int u1 = a1 <= a0 ? b1 : b1 <= b0 ? a1 : (a1 > b1 ? a1 : b1);
        size_t r = (size_t)y * s_w;
        if (a0 == b0 && a1 == b1 && !memcmp(nw + r + u0, od + r + u0, (size_t)(u1 - u0) * 2)) continue;
        if (u0 < x0) x0 = u0;
        if (u1 > x1) x1 = u1;
        if (y0 > y) y0 = y;
        y1 = y;
    }
    if (y1 < 0) return false;
    *box = (lv_area_t){ x0, y0, x1 - 1, y1 };
    return true;
}

static void show_slot(int slot, bool all)   // all: a new face's first frame (every picture swapped, seen or not)
{
    lv_area_t a, box;
    lv_obj_get_coords(s_img, &a);
    bool part = s_live_slot == (slot ^ 1) && lv_image_get_src(s_img) == &s_live && s_span[0] && s_span[1] &&
                s_live.header.w == s_w && s_live.header.h == s_h && lv_area_get_width(&a) == s_w &&
                lv_area_get_height(&a) == s_h && lv_image_get_scale_x(s_img) == LV_SCALE_NONE &&
                lv_image_get_scale_y(s_img) == LV_SCALE_NONE && lv_image_get_rotation(s_img) == 0 && !all;
    s_live = s_dsc[slot];   // the same descriptor, this buffer's pixels
    s_live_slot = slot;
    if (part) {
        if (changed_box(slot, &box)) {
            lv_area_move(&box, a.x1, a.y1);
            lv_obj_invalidate_area(s_img, &box);
        }
    } else {
        lv_image_set_src(s_img, &s_live);
        lv_obj_invalidate(s_img);
    }
    // mirrors: ask the parent (an image with no picture yet has no size, so it never looks visible)
    for (int m = 0; m < 2; m++)
        if (s_mirror[m] && (all || lv_obj_is_visible(lv_obj_get_parent(s_mirror[m])))) {
            lv_image_set_src(s_mirror[m], &s_dsc[slot]);
            if (all) lv_obj_invalidate(s_mirror[m]);
        }
}

static void talk_step(int *slot)
{
    sprite_state_t want = s_want;
    // listening while you hold BOOT; anything after (thinking, working) is the thinking still
    int i = want == SPR_LISTENING ? 0 : 1;
    if (!s_talk_still[i]) i ^= 1;   // the pal has no such row: the other pose
    if (!s_talk_still[i]) i = -1;   // neither: the frame stays as it was, no arc stamped
    if (i >= 0 && want != s_still_shown) {   // new pose: copy its still in (also wipes the old arc)
        uint8_t *dst = s_buf[*slot];
        memcpy(dst, s_talk_still[i], (size_t)s_w * s_h * 2);
        spans_full(*slot);
        if (s_ov_on || s_r2_on || s_voice_on) stamp_overlay(dst, s_w, s_h);
        bsp_display_lock(-1);
        show_slot(*slot, false);
        bsp_display_unlock();
        s_still_shown = want;
        *slot ^= 1;
        return;
    }
    // only stamp over a still of our own: a later still copy wipes it again
    if (!s_voice_on || s_still_shown == SPR_COUNT) return;
    int shown = *slot ^ 1;   // the frame LVGL has now: stamp the bars again in place
    bsp_display_lock(-1);
    stamp_overlay(s_buf[shown], s_w, s_h);
    spans_full(shown);
    // redraw only the band's corner (top right, down past 3 o'clock for the mic
    // badge), not the whole pal: ~a third of the pixels, so the bars move smoothly
    lv_area_t a;
    lv_obj_get_coords(s_img, &a);
    lv_area_t band = { a.x1 + s_w / 2, a.y1, a.x2, a.y1 + s_h / 2 + 80 };
    if (band.y2 > a.y2) band.y2 = a.y2;
    lv_obj_invalidate_area(s_img, &band);
    bsp_display_unlock();
}

// State changes cross-fade over ~0.3 s (5 frames at the usual 18 fps)
#define FADE_FRAMES 5
// ---- the Pals switcher's middle pal (sprites_guest)
static volatile int s_guest_gen;
static char s_guest_pal[24];
static lv_obj_t *s_guest_img;
static void (*s_guest_first)(const lv_image_dsc_t *);
void sprites_guest(const char *pal, lv_obj_t *img, void (*first)(const lv_image_dsc_t *d))
{
    strlcpy(s_guest_pal, pal && img ? pal : "", sizeof(s_guest_pal));
    s_guest_img = pal ? img : NULL;
    s_guest_first = first;
    s_guest_gen++;
}
// dst = dst * (32 - k) / 32 + old * k / 32, per RGB565 channel
static void blend565(uint16_t *dst, const uint16_t *old, size_t n, int k)
{
    for (size_t i = 0; i < n; i++) {
        uint32_t a = dst[i], b = old[i];
        if (a == b) continue;
        // spread to 0x07E0F81F so all three channels blend in one multiply
        a = (a | a << 16) & 0x07E0F81F;
        b = (b | b << 16) & 0x07E0F81F;
        uint32_t c = ((a * (32 - k) + b * k) >> 5) & 0x07E0F81F;
        dst[i] = (uint16_t)(c | c >> 16);
    }
}

static bool resize_buffers(int nw, int nh);
// Camera player mode (memory audit 19 Dec, #5): the pal's two frame buffers, its packed-frame stage,
// the row spans and the quick-ask stills go back to PSRAM (up to ~1.7 MB for a 466 px pal) while
// the full-screen camera player covers everything. Player task only.
static bool s_rel_failed;   // one perf note per failed rebuild, not one every 250 ms
static void frames_release(void)
{
    bsp_display_lock(-1);   // nothing may draw from them once they're gone
    lv_image_set_src(s_img, NULL);
    for (int m = 0; m < 2; m++) if (s_mirror[m]) lv_image_set_src(s_mirror[m], NULL);
    if (s_guest_img) lv_image_set_src(s_guest_img, NULL);
    for (int i = 0; i < 2; i++) { lv_image_cache_drop(&s_dsc[i]); s_dsc[i].data = NULL; }
    bsp_display_unlock();
    if (s_buf[1] == s_buf[0]) s_buf[1] = NULL;   // one buffer for both (frames_rebuild's last resort)
    for (int i = 0; i < 2; i++) {
        bigbuf_put(s_buf[i]); s_buf[i] = NULL;   // to the next taker (a clip, the face again)
        heap_caps_free(s_span[i]); s_span[i] = NULL;
        heap_caps_free(s_talk_still[i]); s_talk_still[i] = NULL;
    }
    s_talk_still_dir[0] = 0;   // read again after
    // (the stage stays: 32 KB, and without it no frame of the face can be read when the player closes)
    heap_caps_free(bounce);   // the card-read buffer too: 8 KB of internal RAM the player's decoding may need
    bounce = NULL;
    s_rel_failed = false;
    ESP_LOGI(TAG, "camera player: frames let go; PSRAM free %u KB (largest %u KB)",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}
static int64_t s_rel_fail_since;
static bool frames_rebuild(void)
{
    bool was_out = !s_buf[0] || !s_buf[1];
    for (int i = 0; i < 2; i++)
        if (!s_buf[i]) s_buf[i] = bigbuf_get((size_t)s_w * s_h * 2, true);   // the clip's blocks, as they are
    // 23 Dec 7:01 PM ("background missing"): PSRAM in pieces (largest 296 KB) after the camera player, so the
    // second 434 KB frame never came and home stayed without its face. Past 2 s, one buffer serves both: a frame
    // may tear while it decodes, but the face is there
    if (s_buf[0] && !s_buf[1] && s_rel_failed && esp_timer_get_time() - s_rel_fail_since > 2000000) {
        s_buf[1] = s_buf[0];
        use_log("pal: back with one frame buffer (PSRAM largest %u KB)", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    }
    if (!s_buf[0] || !s_buf[1]) {
        if (!s_rel_failed)
            perf_note("{\"k\":\"playermode_rebuild_fail\",\"psram_free_kb\":%u,\"psram_largest_kb\":%u}",
                      (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                      (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        if (!s_rel_failed) use_log("pal: no room to come back yet (PSRAM largest %u KB)", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        if (!s_rel_failed) s_rel_fail_since = esp_timer_get_time();
        s_rel_failed = true;
        return false;
    }
    bsp_display_lock(-1);
    for (int i = 0; i < 2; i++) s_dsc[i].data = s_buf[i];
    bsp_display_unlock();
    if (was_out) mem_note("face frames back");
    return true;
}
static TaskHandle_t s_player_th;
void sprites_poke(void) { if (s_player_th) xTaskNotifyGive(s_player_th); }

static void player_task(void *arg)
{
    s_player_th = xTaskGetCurrentTaskHandle();
    sprite_state_t cur = SPR_COUNT;
    bool cur_low = false;
    bool sleep_dim = false;   // sleep plays the idle loop (a one-loop face): dimmed here, as the converter's copy was
    sprite_hdr_t h = {0};
    FILE *f = NULL;
    vplay_t *vid = NULL;
    uint16_t *fade_from = NULL;   // last picture of the previous state, blended out over ~0.3 s
    int fade_left = 0;   // this row as video (CONFIG_PUFFS_VIDEO_PALS), when the pal has a clip
    int frame = 0, slot = 0;
    bool face_pending = false;   // the face opened is a newly chosen one (s_face_new)
    FILE *pre_f = NULL;          // the new face's file, opened before a re-size frees the old frames
    sprite_hdr_t pre_h;
    sprite_state_t pre_want = SPR_IDLE;
    bool pre_idle = false;
    int pre_fails = 0, open_fails = 0, read_fails = 0;
    size_t frame_bytes = (size_t)s_w * s_h * 2;
    for (;;) {
        bigbuf_trim();   // big blocks nobody took in 3 s go back
        // ---- camera player mode: everything this task holds in PSRAM goes back while it plays
        if (s_rel_req && !s_rel_gone) {
            if (f) fclose(f);
            f = NULL;
            vplay_close(vid);
            vid = NULL;
            bigbuf_drop(fade_from);
            fade_from = NULL;
            fade_left = 0;
            frames_release();
            cur = SPR_COUNT;   // opened again from frame 0 after the rebuild
            frame = slot = 0;
            s_rel_gone = true;
        }
        if (s_rel_gone) {
            if (s_rel_req) { vTaskDelay(pdMS_TO_TICKS(30)); continue; }
            // a pal of another size chosen meanwhile (the one shown was hidden, 23 Dec 7:01 PM): the re-size below
            // makes the new pal's frames; rebuilding the old size first could wait for room forever
            if (!s_resize_w && !frames_rebuild()) { vTaskDelay(pdMS_TO_TICKS(250)); continue; }   // no room yet: the pal waits, never a crash
            frame_bytes = (size_t)s_w * s_h * 2;
            s_rel_gone = false;
            s_rebuilt_show = true;
        }
        if (s_resize_w && !pre_f) {   // the new face's file opens BEFORE the old face's frames go (never a blank home:
            // a new face that can't open yet leaves the old one on screen; a face once stayed blank 37 s)
            pre_want = s_want;
            pre_f = open_state_wh(pre_want, &pre_h, s_resize_w, s_resize_h);
            pre_idle = !pre_f && pre_want != SPR_IDLE && (pre_f = open_state_wh(SPR_IDLE, &pre_h, s_resize_w, s_resize_h)) != NULL;
            if (!pre_f) {
                if (!pre_fails++) face_open_log("won't open yet: the last face stays");
                else if (pre_fails % 40 == 0) face_open_log("still won't open");
                vTaskDelay(pdMS_TO_TICKS(250));
                continue;
            }
            if (pre_fails) use_log("pal: %s opened after %d tries", s_pal, pre_fails);
            pre_fails = 0;
        }
        if (s_resize_w) {   // a pal of another size (sheet #35, 12 Dec): re-size here, no restart
            int nw = s_resize_w, nh = s_resize_h;
            s_resize_w = 0;
            if (f) fclose(f);
            f = NULL;
            vplay_close(vid);
            vid = NULL;
            bigbuf_drop(fade_from);
            fade_from = NULL;
            fade_left = 0;
            bool sized = resize_buffers(nw, nh);
            for (int r = 0; !sized && r < PAL_RESIZE_TRIES; r++) {   // the picker's pictures go back as it slides away (23 Dec)
                vTaskDelay(pdMS_TO_TICKS(300));
                sized = resize_buffers(nw, nh);
            }
            if (sized) {
                snprintf(s_face_note, sizeof(s_face_note), "face %s: %dx%d frames, PSRAM free %u KB, largest %u KB", s_pal, nw, nh,
                         (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                         (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
                s_face_note_new = true;
            } else {   // no room for the new size even with the old freed
                if (pre_f) { fclose(pre_f); pre_f = NULL; }
                snprintf(s_face_note, sizeof(s_face_note), "face %s FAILED: no room for %dx%d frames (PSRAM free %u KB, largest %u KB); back to %s",
                         s_pal, nw, nh, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                         (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024), s_prev_pal);
                s_face_failed = true;
                s_face_note_new = true;
                // never a restart (two crashes on battery while pals were switched, owner 13 Dec):
                // back to the pal it was, at its own size. (Its name stays in NVS for the next
                // boot, which has the room: this task's stack is in PSRAM, so no flash write here.)
                storage_event("pal %s: no room for %dx%d frames (PSRAM free %u KB, largest %u KB): staying on %s",
                              s_pal, nw, nh, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                              (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024), s_prev_pal);
                strlcpy(s_pal, s_prev_pal, sizeof(s_pal));
                snprintf(s_dir, sizeof(s_dir), "/sdcard/puffs/sprites/%s", s_pal);
                if (voicechat_on()) voicechat_wake();   // Voice chat (beta): back to its stills
                s_reopen = true;
                while (!resize_buffers(s_prev_w, s_prev_h)) {   // its own size was there a moment ago
                    storage_event("pal %s: no room for its own %dx%d frames yet: waiting", s_pal, s_prev_w, s_prev_h);
                    vTaskDelay(pdMS_TO_TICKS(2000));
                }
            }
            frame_bytes = (size_t)s_w * s_h * 2;
            cur = SPR_COUNT;
            frame = slot = 0;
        }
        if (s_lend && (s_talk_still[0] || s_talk_still[1])) {   // ~870 KB lent to the Pals picker
            for (int i = 0; i < 2; i++) { heap_caps_free(s_talk_still[i]); s_talk_still[i] = NULL; }
            s_talk_still_dir[0] = 0;   // loaded again after the picker closes
        }
        // While a note records, the card belongs to the recorder: hold the
        // current frame instead of streaming 200 KB frames alongside it.
        if (s_close_req) {   // let go of every file so the folder can be renamed
            idle_cache_drop();   // the pal is being replaced
            if (f) fclose(f);
            f = NULL;
            vplay_close(vid);
            vid = NULL;
            s_close_req = false;
            s_closed = true;
        }
        // ---- the switcher's middle pal: its idle row into the switcher's picture, these buffers
        static FILE *g_f;
        static sprite_hdr_t g_h;
        static int g_gen, g_frame;
        static bool g_shown, g_own_back;
        if (s_guest_gen != g_gen) {
            char pal[24];
            bsp_display_lock(-1);
            g_gen = s_guest_gen;
            strlcpy(pal, s_guest_pal, sizeof(pal));
            bsp_display_unlock();
            if (g_f) { fclose(g_f); g_f = NULL; g_own_back = true; }   // home's frame comes back once
            g_frame = 0;
            g_shown = false;
            if (pal[0]) {
                char path[96];
                snprintf(path, sizeof(path), "/sdcard/puffs/sprites/%s/idle.bin", pal);
                g_f = fopen(path, "rb");
                if (g_f && (fread(&g_h, sizeof(g_h), 1, g_f) != 1 || memcmp(g_h.magic, "PSPR", 4) || (g_h.version != 1 && g_h.version != 2) ||
                            g_h.format != 0 || g_h.w != s_w || g_h.h != s_h || g_h.frames == 0)) {
                    ESP_LOGI(TAG, "switcher: %s isn't %dx%d frames, its still stays", pal, s_w, s_h);
                    fclose(g_f);
                    g_f = NULL;
                }
                if (g_f) {
                    if (f) { fclose(f); f = NULL; }   // home's row is opened again afterwards
                    cur = SPR_COUNT;
                    s_from_mem = false;
                    bigbuf_drop(fade_from);
                    fade_from = NULL;
                    fade_left = 0;
                    spans_full(0);
                    spans_full(1);
                    ESP_LOGI(TAG, "switcher: %s plays (PSRAM free %u KB, largest %u KB)", pal,
                             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
                }
            }
        }
        if (g_f) {
            if (s_paused) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
            TickType_t gt0 = xTaskGetTickCount();
            int gfd = fileno(g_f);
            if (g_frame >= g_h.frames) g_frame = 0;
            if (g_frame == 0) lseek(gfd, sizeof(g_h), SEEK_SET);
            bool ok;
            if (g_h.version == 2) {
                uint32_t len = 0;
                if (!s_stage) s_stage = heap_caps_malloc(STAGE_BYTES, MALLOC_CAP_SPIRAM);
                for (int i = 0; i < 2; i++)
                    if (!s_span[i]) {
                        s_span[i] = heap_caps_malloc(s_h * 4, MALLOC_CAP_SPIRAM);
                        for (int y = 0; s_span[i] && y < s_h; y++) { s_span[i][2 * y] = 0; s_span[i][2 * y + 1] = s_w; }
                    }
                ok = s_stage && s_span[0] && s_span[1] && read_all(gfd, (uint8_t *)&len, 4) == 4 && len <= (size_t)s_w * s_h * 2 + s_h * 4 &&
                     unpack_stream(read_all_fn, gfd, len, slot, s_w, s_h);
                if (ok) bottom_clean(slot, s_w, s_h);
            } else {
                ok = read_all(gfd, s_buf[slot], frame_bytes) == frame_bytes;
            }
            if (!ok) { fclose(g_f); g_f = NULL; g_own_back = true; continue; }
            bsp_display_lock(-1);
            if (s_guest_gen == g_gen && s_guest_img) {   // still wanted (a swipe stops it under this lock)
                if (!g_shown && s_guest_first) s_guest_first(&s_dsc[slot]);
                g_shown = true;
                lv_image_set_src(s_guest_img, &s_dsc[slot]);
                lv_obj_invalidate(s_guest_img);
            }
            bsp_display_unlock();
            slot ^= 1;
            g_frame++;
            TickType_t period = pdMS_TO_TICKS(g_h.loop_ms / g_h.frames);
            xTaskDelayUntil(&gt0, period ? period : 1);
            continue;
        }

        // listening on home (BOOT, follow-up, hands-free): the listening row keeps
        // playing from the card under the bars (owner 9 Dec: the face moves),
        // read straight into PSRAM so Wi-Fi keeps its internal RAM
        bool listen_anim = !s_paused && s_hold == SPRITES_HOLD_TALK && s_want == SPR_LISTENING;
        s_lean = listen_anim;
        if (listen_anim && bounce) {
            heap_caps_free(bounce);
            bounce = NULL;
        }
        if (s_face_new && !s_face_late_logged && esp_timer_get_time() - s_face_new_at > 3000000) {
            s_face_late_logged = true;   // why a chosen face isn't on screen yet
            use_log("pal: %s not shown 3 s after it was chosen (hold %x, paused %d, file %d)", s_pal, (unsigned)s_hold,
                    (int)s_paused, f != NULL);
        }
        if ((s_paused || held()) && !listen_anim && !g_own_back && !s_rebuilt_show && !s_face_new && !face_pending) {
            // a persistent hold (a panel, the chat, a quick ask): no card reads
            // for a while, so the internal DMA read buffer goes back to Wi-Fi
            if ((s_hold & ~7u) && bounce) {
                heap_caps_free(bounce);
                bounce = NULL;
            }
            // a fade cut short by a cover or hold: its ~180 KB snapshot goes back now, not
            // whenever the pal next runs (Music re-open was 184 KB short, 11 Dec 1:24)
            if (fade_from) {
                bigbuf_drop(fade_from);   // the room is wanted now (whatever covers the pal)
                fade_from = NULL;
                fade_left = 0;
            }
            if (!s_paused && s_hold == SPRITES_HOLD_TALK) {
                talk_step(&slot);
                vTaskDelay(pdMS_TO_TICKS(30));   // ~30 fps bars (was 80 ms: ~10 fps, owner 9 Dec)
                continue;
            }
            if (pwrsleep_light_on()) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));   // leaving the light dot pokes it
            else vTaskDelay(pdMS_TO_TICKS(s_paused ? 100 : 20));
            continue;
        }
        s_still_shown = SPR_COUNT;
        if (!s_rebuilt_show) load_talk_stills();   // once per pal, while the card is free (after the pal is back)
        sprite_state_t want = s_want;
        bool low = s_low_color;
        if (want != cur || !f || (want == SPR_SLEEP && low != cur_low) || s_reopen) {
            if (s_face_new) face_pending = true;   // this opening is the new face's: its first frame shows everywhere
            s_reopen = false;
            cur_low = low;
            // a new state (not the first): fade from the picture on screen now
            if (cur != SPR_COUNT && want != cur && s_buf[slot ^ 1]) {
                if (!fade_from) fade_from = bigbuf_get((size_t)s_w * s_h * 2, false);   // a pooled block if one waits; freed outright after (an app opened just after a wake wants the room)
                if (fade_from) { memcpy(fade_from, s_buf[slot ^ 1], (size_t)s_w * s_h * 2); fade_left = FADE_FRAMES; }
            }
            if (f) fclose(f);
            vplay_close(vid);
            vid = NULL;
            sleep_dim = false;
            if (pre_f && pre_want == want && pre_h.w == s_w && pre_h.h == s_h) {   // opened before the re-size
                f = pre_f;
                h = pre_h;
                sleep_dim = pre_idle && want == SPR_SLEEP && !low;
            } else {
                if (pre_f) fclose(pre_f);
                f = open_state(want, &h);
                if (!f && want != SPR_IDLE) {   // missing row: idle
                    f = open_state(SPR_IDLE, &h);
                    sleep_dim = f && want == SPR_SLEEP && !low;   // not on the 8-colour panel: dimmed would go dark
                }
            }
            pre_f = NULL;
            if (!f && (s_face_new || face_pending) && !open_fails++) face_open_log("won't open");
            if (f) open_fails = 0;
            cur = want;
            frame = 0;
#if CONFIG_PUFFS_VIDEO_PALS
            if (f && !(cur == SPR_SLEEP && low)) {   // the 8-color sleep loop stays frames
                char vp[96];
                // clips are named v<size>-<state>.bin so the Wi-Fi upload takes them
#if CONFIG_PUFFS_VIDEO_LIGHT
                if (s_light_vid && cur != SPR_SLEEP) {   // the pal on white, if it has it
                    snprintf(vp, sizeof(vp), "%s/v%d-%s-light.bin", s_dir, CONFIG_PUFFS_VIDEO_SIZE, state_file(cur));
                    vid = vplay_open(vp);
                }
#endif
                if (!vid) {
                    snprintf(vp, sizeof(vp), "%s/v%d-%s.bin", s_dir, CONFIG_PUFFS_VIDEO_SIZE, state_file(cur));
                    vid = vplay_open(vp);
                }
            }
#endif
            if (!f) {
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
            if (cur == SPR_IDLE && want == SPR_IDLE) idle_cache_try(fileno(f), s_pal);
            s_from_mem = cur == SPR_IDLE && s_idle_mem && !strcmp(s_idle_pal, s_pal);
        }
        TickType_t t0 = xTaskGetTickCount();
        int fd = fileno(f);   // frames are read with read(): stdio would fetch them in small pieces
        static int64_t loop_t0;
        if (frame == h.frames && loop_t0 && n_loop_read) {   // one line per finished loop
            ESP_LOGI(TAG, "%s: loop %d ms (target %d), %d frames, %s read %d ms/frame%s; internal RAM free %u KB (lowest %u KB), PSRAM free %u KB",
                     NAMES[cur], (int)((esp_timer_get_time() - loop_t0) / 1000), h.loop_ms, h.frames, s_from_mem ? "memory" : "card",
                     (int)(loop_read_us / n_loop_read / 1000), bounce ? "" : " (no read buffer)",
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
            static int64_t s_said_loop;   // and in the log every 5 minutes: the 32 KB stage mustn't slow the face
            if (!s_said_loop || esp_timer_get_time() - s_said_loop > 300000000LL) {
                s_said_loop = esp_timer_get_time();
                use_log("pal: %s %s loop %d ms (target %d), %d frames, %s read %d ms a frame through a %d KB stage", s_pal, NAMES[cur],
                        (int)((esp_timer_get_time() - loop_t0) / 1000), h.loop_ms, h.frames, s_from_mem ? "memory" : "card",
                        (int)(loop_read_us / n_loop_read / 1000), STAGE_BYTES / 1024);
            }
        }
        if (vid && frame == h.frames && loop_t0)
            ESP_LOGI(TAG, "%s: video loop %d ms (target %d), last picture decode %d ms + scale %d ms",
                     NAMES[cur], (int)((esp_timer_get_time() - loop_t0) / 1000), h.loop_ms,
                     vplay_last_decode_us(vid) / 1000, vplay_last_convert_us(vid) / 1000);
        if (frame == 0 || frame == h.frames) {
            loop_t0 = esp_timer_get_time();
            loop_read_us = n_loop_read = 0;
            frame = 0;
            lseek(fd, sizeof(h), SEEK_SET);
            s_idle_pos = sizeof(h);
        }
        int64_t r0 = esp_timer_get_time();
        size_t got = 0;
        bool ok;
        if (vid) {
            ok = vplay_frame(vid, (uint16_t *)s_buf[slot], s_w, s_h);
            for (int y = 0; ok && s_span[slot] && y < s_h; y++) { s_span[slot][2 * y] = 0; s_span[slot][2 * y + 1] = s_w; }
            if (!ok) { vplay_close(vid); vid = NULL; ok = true; frame = 0; continue; }   // broken clip: back to frames
        } else if (h.version == 2) {
            uint32_t len = 0;
            if (!s_stage) s_stage = stage_make();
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
            ok = s_stage && s_span[0] && s_span[1] && src_read(fd, &len, 4) == 4 && len <= (size_t)s_w * s_h * 2 + s_h * 4 &&
                 unpack_stream(src_read, fd, len, slot, s_w, s_h);
            if (ok) bottom_clean(slot, s_w, s_h);
            if (ok && sleep_dim) dim_spans(slot, s_w, s_h);
        } else {
            got = src_read(fd, s_buf[slot], frame_bytes);
            ok = got == frame_bytes;
        }
        loop_read_us += esp_timer_get_time() - r0;
        n_loop_read++;
        vTaskDelay(1);   // 1 ms between frames: other card users get the FatFs lock even when the card is behind (23 Dec 12:05 PM)
        if (!ok) {
            if ((s_face_new || face_pending) && !read_fails++)
                use_log("pal: %s frame %d of %d didn't read (%s, errno %d, from %s)", s_pal, frame, h.frames, NAMES[cur], errno,
                        s_from_mem ? "memory" : "card");
            fclose(f);
            f = NULL;
            continue;
        }
        read_fails = 0;
        if (fade_left > 0 && fade_from) {
            blend565((uint16_t *)s_buf[slot], fade_from, (size_t)s_w * s_h, fade_left * 32 / (FADE_FRAMES + 1));
            for (int y = 0; s_span[slot] && y < s_h; y++) { s_span[slot][2 * y] = 0; s_span[slot][2 * y + 1] = s_w; }
            if (--fade_left == 0) { bigbuf_drop(fade_from); fade_from = NULL; }
        }
        if (s_ov_on || s_r2_on || s_voice_on) {
            stamp_overlay(s_buf[slot], s_w, s_h);
            // the ring, band and arc sit outside the pal's own row spans: mark
            // the rows whole, so the next frame in this buffer wipes them even
            // if the overlay is gone by then (a green cap stayed at the bottom
            // after Recording went off, 9 Dec)
            spans_full(slot);
        }
        bsp_display_lock(-1);
        bool first = face_pending;
        show_slot(slot, first);
        bsp_display_unlock();
        g_own_back = false;   // home's own picture is back after the switcher's pal
        if (first) {
            face_pending = false;
            s_face_new = false;
            int vis = 0, n = 0;
            for (int m = 0; m < 2; m++) if (s_mirror[m]) { n++; vis += lv_obj_is_visible(lv_obj_get_parent(s_mirror[m])); }
            use_log("pal: %s first frame shown %d ms after it was chosen (%dx%d; home face %d of %d seen)", s_pal,
                    (int)((esp_timer_get_time() - s_face_new_at) / 1000), s_w, s_h, vis, n);
        }
        if (s_rebuilt_show) {
            s_rebuilt_show = false;
            use_log("pal: back (camera player closed %d ms ago)", (int)((esp_timer_get_time() - s_rel_back_at) / 1000));
        }
        slot ^= 1;
        frame++;
        TickType_t period = pdMS_TO_TICKS(h.loop_ms / h.frames);
        // if the card or the drawing is slow, it just plays slower: behind, it lets a tick pass
        // before it wants the display lock again and counts from now (lock_fair_logic.h)
        if (pal_frame_behind(xTaskDelayUntil(&t0, period ? period : 1) == pdTRUE)) {
            vTaskDelay(1);
            t0 = xTaskGetTickCount();
        }
    }
}

// ------------------------------------------------------------------ pals
// Which pal plays is saved in NVS ("puffs"/"pal"); the Kconfig set is the default.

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
    return storage_ready() && read_hdr(pal, &h);   // any size: a different one restarts the player (below)
}

const char *sprites_pal(void) { return s_pal; }

// Runs in the player task with no file open: frees everything sized to the old pal (both frame
// buffers, the spans, the packed-frame stage, the talk stills, the idle cache), then takes the
// new size. The picture shows nothing for the moment in between, under the display lock.
static bool resize_buffers(int nw, int nh)
{
    int64_t t0 = esp_timer_get_time();
    size_t before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    bsp_display_lock(-1);
    lv_image_set_src(s_img, NULL);
    for (int m = 0; m < 2; m++) if (s_mirror[m]) lv_image_set_src(s_mirror[m], NULL);
    for (int i = 0; i < 2; i++) lv_image_cache_drop(&s_dsc[i]);
    bsp_display_unlock();
    idle_cache_drop();
    if (s_buf[1] == s_buf[0]) s_buf[1] = NULL;   // one buffer for both (frames_rebuild's last resort)
    for (int i = 0; i < 2; i++) {
        bigbuf_put(s_buf[i]); s_buf[i] = NULL;   // to the next taker (a clip, the face again)
        heap_caps_free(s_span[i]); s_span[i] = NULL;
        heap_caps_free(s_talk_still[i]); s_talk_still[i] = NULL;
    }
    s_talk_still_dir[0] = 0;
    for (int i = 0; i < 2; i++) {
        s_buf[i] = bigbuf_get((size_t)nw * nh * 2, true);
        if (!s_buf[i]) return false;
    }
    // the read stage and row spans now too, while the old face's room is free: made later, after the new face's
    // talk stills and idle loop had taken the big blocks, the stage didn't fit and no frame could be read until
    // Faces lent the stills back
    if (!s_stage) s_stage = heap_caps_malloc(STAGE_BYTES, MALLOC_CAP_SPIRAM);   // (the same size for every face: kept)
    if (!s_stage) return false;
    for (int i = 0; i < 2; i++) {
        s_span[i] = heap_caps_malloc(nh * 4, MALLOC_CAP_SPIRAM);
        if (!s_span[i]) return false;
        for (int y = 0; y < nh; y++) { s_span[i][2 * y] = 0; s_span[i][2 * y + 1] = nw; }
    }
    s_w = nw;
    s_h = nh;
    for (int i = 0; i < 2; i++)
        s_dsc[i] = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = s_w, .h = s_h, .stride = s_w * 2 },
            .data_size = (uint32_t)s_w * s_h * 2,
            .data = s_buf[i],
        };
    bsp_display_lock(-1);
    lv_obj_set_size(s_img, s_w, s_h);
    pal_place();
    bsp_display_unlock();
    ESP_LOGI(TAG, "pal %s: frames now %dx%d, switched in %d ms; PSRAM free %u KB (was %u)", s_pal, s_w, s_h,
             (int)((esp_timer_get_time() - t0) / 1000), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(before / 1024));
    return true;
}

// Is there room to switch to this pal now? Same size: always. Another size: what's free plus the
// frames the switch frees must cover the new frames and leave PAL_SWITCH_FLOOR (pals_logic.h).
bool sprites_pal_fits(const char *pal)
{
    sprite_hdr_t h;
    if (!read_hdr(pal, &h) || !s_w || (h.w == s_w && h.h == s_h)) return true;
    size_t own = (size_t)s_w * s_h * 2 * 2;
    for (int i = 0; i < 2; i++) if (s_talk_still[i]) own += (size_t)s_w * s_h * 2;
    (void)0;   // (the stage is STAGE_BYTES for every face: nothing given back on a switch)
    return pals_switch_fits(heap_caps_get_free_size(MALLOC_CAP_SPIRAM), own, h.w, h.h);
}

bool sprites_face_note_take(char *out, size_t n, bool *failed)
{
    if (!s_face_note_new) return false;
    s_face_note_new = false;
    strlcpy(out, s_face_note, n);
    if (failed) *failed = s_face_failed;
    s_face_failed = false;
    return true;
}

bool sprites_pal_resizes(const char *pal)
{
    sprite_hdr_t h;
    return read_hdr(pal, &h) && s_w && (h.w != s_w || h.h != s_h);
}

bool sprites_set_pal(const char *pal)
{
    if (!sprites_pal_present(pal)) return false;
    sprite_hdr_t h;
    bool resize = read_hdr(pal, &h) && s_w && (h.w != s_w || h.h != s_h);
    if (resize && !sprites_pal_fits(pal)) {   // refused, never a restart: the current pal stays
        storage_event("pal %s (%dx%d): no room to switch (PSRAM free %u KB): staying on %s", pal, h.w, h.h,
                      (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), s_pal);
        snprintf(s_face_note, sizeof(s_face_note), "face %s FAILED: no room to switch to %dx%d (PSRAM free %u KB, largest %u KB); staying on %s",
                 pal, h.w, h.h, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024), s_pal);
        s_face_failed = true;
        s_face_note_new = true;
        return false;
    }
    if (resize) {   // the pal to go back to if the frames still don't fit (fragmentation)
        strlcpy(s_prev_pal, s_pal, sizeof(s_prev_pal));
        s_prev_w = s_w;
        s_prev_h = s_h;
    }
    strlcpy(s_pal, pal, sizeof(s_pal));
    snprintf(s_dir, sizeof(s_dir), "/sdcard/puffs/sprites/%s", s_pal);
    if (voicechat_on()) voicechat_wake();   // Voice chat (beta): the new pal's stills
    if (resize) {   // a pal drawn at another size: the player re-sizes its buffers first (sheet #35: no restart)
        ESP_LOGI(TAG, "pal %s is %dx%d (was %dx%d): switching size", s_pal, h.w, h.h, s_w, s_h);
        s_resize_h = h.h;
        s_resize_w = h.w;   // last: the player acts on w
    }
    s_face_new_at = esp_timer_get_time();
    s_face_late_logged = false;
    s_reopen = true;
    s_face_new = true;
    use_log("pal: %s chosen (hold %x, paused %d%s)", s_pal, (unsigned)s_hold, (int)s_paused, resize ? ", new size" : "");
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) {
        nvs_set_str(n, "pal", s_pal);
        nvs_commit(n);
        nvs_close(n);
    }
    ESP_LOGI(TAG, "pal: %s", s_pal);
    single_check();
    return true;
}

static uint8_t *load_still_file(const char *path, int *w, int *h, bool player)
{
    sprite_hdr_t hd;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    bool hdr_ok = fread(&hd, sizeof(hd), 1, f) == 1 && !memcmp(hd.magic, "PSPR", 4) && (hd.version == 1 || hd.version == 2) &&
                  hd.format == 0 && hd.w > 0 && hd.w <= 466 && hd.h > 0 && hd.h <= 466;
    fclose(f);
    if (!hdr_ok) return NULL;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    size_t bytes = (size_t)hd.w * hd.h * 2;
    uint8_t *buf = heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM), *stage = NULL;
    bool ok = buf && lseek(fd, sizeof(hd), SEEK_SET) == sizeof(hd);
    if (!buf) ESP_LOGW(TAG, "still %s: no room for %u KB (PSRAM largest %u KB)", path, (unsigned)(bytes / 1024),
                       (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    if (ok && hd.version == 2) {
        // row by row, straight into the picture: no second whole-frame buffer
        // (that one failed once PSRAM got tight: pals "Not on card", 9 Dec)
        // the middle frame of the loop, not the first (owner, 23 Dec 11:01 AM photo: reindeer5 fades in from black,
        // its first frame is empty, so the home face never measured it and drew it at the last face's place and size)
        uint32_t len = 0;
        for (int skip = vc_still_frame(hd.frames); ok && skip > 0; skip--)
            ok = read(fd, &len, 4) == 4 && len <= bytes + hd.h * 4 && lseek(fd, len, SEEK_CUR) > 0;
        ok = ok && read(fd, &len, 4) == 4 && len <= bytes + hd.h * 4;
        for (int y = 0; ok && y < hd.h; y++) {
            uint8_t rh[4];
            if (read(fd, rh, 4) != 4) { ok = false; break; }
            uint16_t x0 = rh[0] | rh[1] << 8, n = rh[2] | rh[3] << 8;
            if (x0 + n > hd.w) { ok = false; break; }
            if (n && read_all_b(fd, buf + ((size_t)y * hd.w + x0) * 2, n * 2, player) != (size_t)n * 2) { ok = false; break; }
        }
    } else if (ok) {
        ok = read_all_b(fd, buf, bytes, player) == bytes;
    }
    close(fd);
    heap_caps_free(stage);
    if (!ok) { heap_caps_free(buf); return NULL; }
    *w = hd.w;
    *h = hd.h;
    return buf;
}

// First idle frame of a pal as a still picture (PSRAM, w x h RGB565), for the
// Pals app and the Apps tile. Free with heap_caps_free.
// Where the art is in a face's frame, from the middle idle frame's rows read one at a time (a 1 KB row, never a
// whole still): the home face's place can't wait on a 290 KB block of PSRAM (23 Dec 5:56 PM: PSRAM's largest block
// was 280 KB, the 380 px still didn't load, and one face showed in the last one's place). Packed (version 2) sets only.
bool sprites_measure(const char *pal, int *w, int *h, int box[4])
{
    if (!storage_ready() || !pal || !*pal) return false;
    char path[96];
    snprintf(path, sizeof(path), "/sdcard/puffs/sprites/%s/idle.bin", pal);
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    sprite_hdr_t hd;
    bool ok = read(fd, &hd, sizeof(hd)) == sizeof(hd) && !memcmp(hd.magic, "PSPR", 4) && hd.version == 2 && hd.format == 0 &&
              hd.w > 0 && hd.w <= 466 && hd.h > 0 && hd.h <= 466;
    uint16_t row[466];
    uint32_t len = 0;
    for (int skip = ok ? vc_still_frame(hd.frames) : 0; ok && skip > 0; skip--)
        ok = read(fd, &len, 4) == 4 && len <= (uint32_t)hd.w * hd.h * 2 + hd.h * 4 && lseek(fd, len, SEEK_CUR) > 0;
    ok = ok && read(fd, &len, 4) == 4;
    int x0 = hd.w, x1 = -1, y0 = hd.h, y1 = -1;
    for (int y = 0; ok && y < hd.h; y++) {
        uint8_t rh[4];
        if (read(fd, rh, 4) != 4) { ok = false; break; }
        int rx = rh[0] | rh[1] << 8, n = rh[2] | rh[3] << 8;
        if (rx + n > hd.w) { ok = false; break; }
        if (!n) continue;
        if (y & 1) { ok = lseek(fd, n * 2, SEEK_CUR) > 0; continue; }   // every other row, as the stills were measured
        if (read(fd, row, n * 2) != n * 2) { ok = false; break; }
        int a = x0, b = x1;
        vc_box_row(row, rx, n, &a, &b);
        if (b >= 0) {
            x0 = a; x1 = b;
            if (y < y0) y0 = y;
            y1 = y;
        }
    }
    close(fd);
    if (!ok || x1 < 0) return false;
    *w = hd.w;
    *h = hd.h;
    box[0] = x0; box[1] = y0; box[2] = x1; box[3] = y1;
    return true;
}

uint8_t *sprites_load_still(const char *pal, int *w, int *h)
{
    if (!storage_ready()) return NULL;
    char path[96];
    snprintf(path, sizeof(path), "/sdcard/puffs/sprites/%s/idle.bin", pal);
    return load_still_file(path, w, h, false);
}

// The Pals list's picture: a small ready-cropped still in <pal>/preview.bin
// (one RGB565 frame, the same file format), so the list never decodes whole
// 380 px frames (9 Dec: it froze in the Pals list on battery). Sets made by
// tools/sprites_to_sd.py come with one; for others the keychain makes it once
// from the first idle frame and keeps it on the card.
uint16_t *sprites_load_preview(const char *pal, int *side)
{
    if (!storage_ready()) return NULL;
    char path[96];
    int w = 0, h = 0;
    snprintf(path, sizeof(path), "/sdcard/puffs/sprites/%s/preview.bin", pal);
    uint16_t *px = (uint16_t *)load_still_file(path, &w, &h, false);
    if (px && w == h) { *side = w; return px; }
    if (px) heap_caps_free(px);
    return NULL;
}

bool sprites_save_preview(const char *pal, const uint16_t *px, int side)
{
    char path[96], tmp[100];
    snprintf(path, sizeof(path), "/sdcard/puffs/sprites/%s/preview.bin", pal);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    sprite_hdr_t hd = { .magic = {'P', 'S', 'P', 'R'}, .version = 1, .format = 0, .w = side, .h = side, .frames = 1, .loop_ms = 1000 };
    bool ok = fwrite(&hd, sizeof(hd), 1, f) == 1 && fwrite(px, 2, (size_t)side * side, f) == (size_t)side * side;
    ok = fclose(f) == 0 && ok;
    if (ok) { unlink(path); ok = rename(tmp, path) == 0; }
    if (!ok) unlink(tmp);
    return ok;
}

static int s_safe_mode;
void sprites_safe_mode(int mode) { s_safe_mode = mode; }

bool sprites_start(lv_obj_t *img)
{
    if (!storage_ready()) return false;
    if (s_safe_mode >= 2) {   // two freezes in a row: no face from the card this time (main.c)
        ESP_LOGW(TAG, "froze twice in a row: the drawn critter, no face from the card");
        return false;
    }
    strlcpy(s_pal, CONFIG_PUFFS_SPRITE_SET, sizeof(s_pal));
    nvs_handle_t n;
    if (!s_safe_mode && nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) {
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
    // one freeze: the built-in face, if it's on the card; if not, the saved one rather than a blank home
    if (!f && s_safe_mode == 1 && nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) {
        char saved[16];
        size_t len = sizeof(saved);
        sprite_hdr_t hd;
        bool got = nvs_get_str(n, "pal", saved, &len) == ESP_OK && read_hdr(saved, &hd);
        nvs_close(n);
        if (got) {
            strlcpy(s_pal, saved, sizeof(s_pal));
            snprintf(s_dir, sizeof(s_dir), "/sdcard/puffs/sprites/%s", s_pal);
            snprintf(path, sizeof(path), "%s/idle.bin", s_dir);
            f = fopen(path, "rb");
            use_log("pal: after a freeze, the built-in face isn't on the card: the saved one (%s)", f ? "opened" : "won't open either");
        }
    }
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
        s_buf[i] = bigbuf_get((size_t)s_w * s_h * 2, false);
        if (!s_buf[i]) return false;
        memset(s_buf[i], 0, (size_t)s_w * s_h * 2);
        s_dsc[i] = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = s_w, .h = s_h, .stride = s_w * 2 },
            .data_size = (uint32_t)s_w * s_h * 2,
            .data = s_buf[i],
        };
    }
    s_img = img;
    voice_overlay_make();
    single_check();
    bsp_display_lock(-1);
    lv_timer_create(single_tick, 33, NULL);
    bsp_display_unlock();
    // the new pals (380 px, head and shoulders) sit on the bottom edge so the
    // bust runs off the round glass instead of ending in a straight cut (owner 9 Dec)
    if (s_h == 380 || (s_w == 466 && s_h < 466)) {
        bsp_display_lock(-1);
        lv_obj_align(img, LV_ALIGN_BOTTOM_MID, pal_dx(), pal_dy());   // Moss's head sits 10 px right of his frame's centre (measured, 9 Dec)
        bsp_display_unlock();
    }
    s_active = true;
    xTaskCreatePinnedToCoreWithCaps(player_task, "sprites", 8192, NULL, 4, NULL, 1, MALLOC_CAP_SPIRAM);
    ESP_LOGI(TAG, "playing %s (%dx%d)", s_dir, s_w, s_h);
    return true;
}

bool sprites_active(void) { return s_active; }
int sprites_frame_w(void) { return s_w; }
void sprites_clear_mirror(lv_obj_t *img)   // before img is deleted
{
    for (int m = 0; m < 2; m++)
        if (s_mirror[m] == img) s_mirror[m] = NULL;
}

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


// ---- Wi-Fi pal upload support (sync.c)
bool sprites_release_files(int timeout_ms)
{
    s_closed = false;
    s_close_req = true;
    for (int t = 0; t < timeout_ms && !s_closed; t += 20) vTaskDelay(pdMS_TO_TICKS(20));
    return s_closed;
}

void sprites_reload(void)
{
    s_talk_still_dir[0] = 0;   // re-read the talk stills from the new files
    s_reopen = true;
}

// The Pals picker's three pictures need ~825 KB of PSRAM that the quick-ask stills
// (listening, laptop) hold; with both, the picker's pictures failed to load (11 Dec,
// 7:05: grey circles after 50 rounds). Lent while it's open, read again after.
void sprites_lend_stills(bool on)
{
    s_lend = on;
    for (int t = 0; on && t < 20 && (s_talk_still[0] || s_talk_still[1]); t++) vTaskDelay(pdMS_TO_TICKS(10));
}

// The camera player covers everything: let the frames go (on) or build them again (off). Never
// waits (the caller holds the display lock, which the player task takes to clear the picture).
void sprites_release_frames(bool on)
{
    if (!s_active || s_rel_req == on) return;
    if (!on) s_rel_back_at = esp_timer_get_time();
    use_log(on ? "pal: freed (camera player)" : "pal: coming back (camera player closed)");
    s_rel_req = on;
}
bool sprites_frames_released(void) { return s_rel_gone; }
unsigned sprites_bounce_internal(void) { return bounce ? BOUNCE_BYTES : 0; }

// Who else may hold card files when a face won't open (logged with the failure)
static void face_open_log(const char *what)
{
    use_log("pal: %s %s (%s; moving-pal maker %d, voice clips %d, PSRAM largest %u KB)", s_pal, what, s_open_why,
            (int)vcpal_busy(), (int)vcpal_streaming(), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}

// The read stage (one packed frame). If PSRAM has no block for it, the talk stills and the idle loop in
// memory go back first (they're made again at rest): a face with no stage can't show a frame at all.
static uint8_t *stage_make(void)
{
    size_t n = STAGE_BYTES;
    // retried each frame: one line when it first fails, then at most every 30 s, and one when it's made at last
    static int s_fails;
    static int64_t s_fail_us, s_said_us, s_try_us;
    if (s_fails && esp_timer_get_time() - s_try_us < 250000) return NULL;   // at most every 250 ms
    s_try_us = esp_timer_get_time();
    uint8_t *m = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (m) {
        if (s_fails) use_log("pal: %s read stage made after %d tries, %d ms", s_pal, s_fails, (int)((esp_timer_get_time() - s_fail_us) / 1000));
        s_fails = 0;
        return m;
    }
    unsigned big = (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024);
    for (int i = 0; i < 2; i++) { heap_caps_free(s_talk_still[i]); s_talk_still[i] = NULL; }
    s_talk_still_dir[0] = 0;   // loaded again next pass, after the stage has its block
    idle_cache_drop();
    m = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    int64_t now = esp_timer_get_time();
    if (!s_fails) s_fail_us = now;
    if (m || !s_fails || now - s_said_us > 30000000LL) {
        s_said_us = now;
        use_log("pal: %s no room for its %u KB read stage (largest %u KB): stills and idle loop given back, %s", s_pal,
                (unsigned)(n / 1024), big, m ? "made" : "STILL no room");
    }
    s_fails = m ? 0 : s_fails + 1;
    return m;
}
