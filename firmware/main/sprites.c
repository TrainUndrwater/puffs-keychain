#include <fcntl.h>
#include "nvs.h"
#include <math.h>
#include "sprites.h"
#include "esp_random.h"
#include <sys/stat.h>
#include "vplay.h"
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
static const char *NAMES[SPR_COUNT] = { "idle", "listening", "thinking", "saved", "working", "weather", "notes", "confirm", "sleep", "dizzy", "fall", "wake",
                                              "g_nod", "g_shrug", "g_wave", "g_point" };

typedef struct __attribute__((packed)) {
    char magic[4];
    uint8_t version, format;
    uint16_t w, h, frames, loop_ms;
} sprite_hdr_t;

static lv_obj_t *s_img, *s_mirror[2];
static volatile sprite_state_t s_want = SPR_IDLE;
static volatile bool s_paused;
static volatile bool s_close_req, s_closed;   // a pal folder is about to be swapped
static volatile uint8_t s_hold;   // UI motion in progress (bit per reason)
static bool s_active;
static uint16_t s_w, s_h;
static uint8_t *s_buf[2];               // double buffer in PSRAM
static lv_image_dsc_t s_dsc[2];
static char s_dir[64];

static volatile bool s_low_color;
void sprites_set_low_color(bool on) { s_low_color = on; }
static volatile bool s_light_vid;
static volatile bool s_gest_on;
void sprites_gestures(bool on) { s_gest_on = on; }

// The next gesture to play: one the pal has, not the one just played.
static sprite_state_t next_gesture(sprite_state_t last)
{
    sprite_state_t have[4];
    int n = 0;
    for (int g = SPR_G_NOD; g <= SPR_G_POINT; g++) {
        char path[96];
        struct stat st;
        snprintf(path, sizeof(path), "%s/%s.bin", s_dir, NAMES[g]);
        if (g != last && stat(path, &st) == 0) have[n++] = (sprite_state_t)g;
    }
    return n ? have[esp_random() % n] : SPR_IDLE;
}
static volatile bool s_reopen;
void sprites_set_light(bool on)
{
    if (on != s_light_vid) { s_light_vid = on; s_reopen = true; }
}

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
static size_t read_all_b(int fd, uint8_t *dst, size_t n, bool use_bounce);
#define read_all(fd, dst, n) read_all_b(fd, dst, n, true)   // player task only
static uint8_t *bounce;                     // internal DMA buffer for card reads
static uint8_t *s_stage;                    // version 2: one packed frame, as read from the card

// Read n bytes through the internal bounce buffer (reading straight into
// PSRAM makes the SD driver fetch one 512-byte sector at a time).
static size_t read_all_b(int fd, uint8_t *dst, size_t n, bool use_bounce)
{
    if (!use_bounce) return read(fd, dst, n);   // other tasks: the player may free the bounce buffer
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

// The idle loop plays most of the time, so when PSRAM has room it is read
// once into memory and played from there: no card reads, so no hitches while
// the card is busy (syncing, recording). Kept only with PSRAM_KEEP_FREE left
// over for Wi-Fi, chat and the rest; otherwise idle streams as before.
#define PSRAM_KEEP_FREE (1536 * 1024)
static char s_pal[16];          // the chosen pal (see "pals" below)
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
// Listening: a purple band along the top-right edge (12..78 degrees, round
// ends), radial white level bars inside it (newest at the top, scrolling
// down the arc), and a small purple mic badge inside the arc. Everything is
// plain pixel writes; the bars stay inside the band, so repainting the band
// each frame wipes the old bars.
#define V_A0      (12.0f * (float)M_PI / 180.0f)
#define V_A1      (78.0f * (float)M_PI / 180.0f)
#define V_BAND    63        // band width, px (5 px thicker again, owner 9 Dec)
#define V_INSET   12        // outer edge, px in from the glass
#define V_BARS    13        // level history (the newest drives the bars)
#define V_FAT     5         // big bouncy bars
#define V_BADGE_R 27
// badge centre: on the band's middle line, 9 degrees below 3 o'clock (just under the arc's end)
#define V_BADGE_C 0.98769f   // cos 9
#define V_BADGE_S 0.15643f   // sin 9
static volatile bool s_voice_on;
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

static void vdisc(const vtarget_t *t, float cx, float cy, float r, uint16_t c)
{
    for (int y = (int)floorf(cy - r); y <= (int)ceilf(cy + r); y++) {
        float dy = y + 0.5f - cy;
        if (dy * dy > r * r) continue;
        float hw = sqrtf(r * r - dy * dy);
        vput_span(t, y, (int)lroundf(cx - hw), (int)lroundf(cx + hw), c);
    }
}

// The mic glyph, white on the badge: a capsule, the U-shaped holder, a stem and a foot.
static void vmic(const vtarget_t *t, float cx, float cy, uint16_t white)
{
    const float k = 1.0f / 1.35f;   // drawn 1.35x: strokes ~5 px thicker overall
    for (int y = (int)cy - 20; y <= (int)cy + 20; y++) {
        float dy = (y + 0.5f - cy) * k;
        int x0 = -1, x1 = -1;
        for (int x = (int)cx - 20; x <= (int)cx + 20; x++) {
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

// cx, cy, R: the circle in the target's own pixels (R = outer edge of the band)
static void voice_draw(const vtarget_t *t, float cx, float cy, float R)
{
    uint16_t purple = lv_color_to_u16(lv_color_hex(SPRITES_VOICE_RGB));
    uint16_t white = 0xFFFF;
    float ri = R - V_BAND, rm = R - V_BAND / 2.0f;
    float t0 = tanf(V_A0), t1 = tanf(V_A1);
    // band, row by row: annulus span on the right, cut to the angle range
    for (int y = (int)(cy - R); y < (int)(cy - ri * sinf(V_A0)) + 1; y++) {
        float dy = cy - (y + 0.5f);   // up is positive
        if (dy <= 0 || dy > R) continue;
        float xo = sqrtf(R * R - dy * dy);
        float xi = dy < ri ? sqrtf(ri * ri - dy * dy) : 0;
        float lo = dy / t1, hi = dy / t0;   // angle <= 78, angle >= 12
        if (xi > lo) lo = xi;
        if (xo < hi) hi = xo;
        if (lo < hi) vput_span(t, y, (int)lroundf(cx + lo), (int)lroundf(cx + hi), purple);
    }
    // round ends
    vdisc(t, cx + rm * cosf(V_A0), cy - rm * sinf(V_A0), V_BAND / 2.0f, purple);
    vdisc(t, cx + rm * cosf(V_A1), cy - rm * sinf(V_A1), V_BAND / 2.0f, purple);
    // five fat, bouncy radial bars (cartoon equalizer), inside the band.
    // Each bar is a spring chasing the voice level with its own weight, so
    // they overshoot and wobble like a cartoon.
    static float pos[V_FAT], vel[V_FAT];
    static int64_t last_us;
    static const float weight[V_FAT] = { 0.75f, 0.95f, 1.0f, 0.9f, 0.8f };
    int64_t now = esp_timer_get_time();
    float dt = last_us ? (now - last_us) / 1e6f : 0.03f;
    last_us = now;
    if (dt > 0.05f) dt = 0.05f;
    float lvl = s_vhist[s_vhead] / 255.0f;
    float bar_r = 7.5f;                                   // 15 px thick, round ends
    float maxhl = V_BAND / 2.0f - bar_r - 2.0f;           // stays inside the band
    for (int i = 0; i < V_FAT; i++) {
        // a little per-bar wiggle so equal levels don't look like one block
        float wig = 0.22f * sinf(now / 1e6f * (9.0f + 2.9f * i) + i);   // lively, cartoon
        float target = lvl * weight[i] + (lvl > 0.05f ? wig : 0);
        if (target < 0) target = 0;
        for (float left = dt; left > 0; left -= 0.004f) {  // stiff, under-damped: bouncy
            float h = left < 0.004f ? left : 0.004f;
            vel[i] += (-420.0f * (pos[i] - target) - 7.0f * vel[i]) * h;   // springier: more overshoot
            pos[i] += vel[i] * h;
        }
        float p = pos[i] < 0 ? 0 : pos[i] > 1.15f ? 1.15f : pos[i];
        float hl = 1.0f + p * maxhl / 1.15f;
        float a = V_A1 - (V_A1 - V_A0) * (i + 1.0f) / (V_FAT + 1.0f);
        float ca = cosf(a), sa = sinf(a);
        // keep every dot of the bar at least 3 px inside the purple band
        float rlo = ri + bar_r + 3.0f, rhi = R - bar_r - 3.0f;
        for (float r = rm - hl; r <= rm + hl; r += 2.0f) {
            float rr = r < rlo ? rlo : r > rhi ? rhi : r;
            vdisc(t, cx + rr * ca, cy - rr * sa, bar_r, white);
        }
    }
    // mic badge just below the arc's lower end, on the right edge (owner, 9 Dec)
    float bx = cx + rm * V_BADGE_C, by = cy + rm * V_BADGE_S;
    vdisc(t, bx, by, V_BADGE_R, purple);
    vmic(t, bx, by, white);
}

// Just the mic badge, where it sits on the voice arc (Messages: no bars, owner 9 Dec).
// Draws into a size x size RGB565A8 buffer; *x, *y get its top-left on screen.
void sprites_mic_badge_render(uint16_t *rgb, uint8_t *alpha, int size, int *x, int *y)
{
    float rm = (233.0f - V_INSET) - V_BAND / 2.0f;
    float bx = 233.0f + rm * V_BADGE_C, by = 233.0f + rm * V_BADGE_S;
    *x = (int)lroundf(bx) - size / 2;
    *y = (int)lroundf(by) - size / 2;
    memset(alpha, 0, (size_t)size * size);
    vtarget_t t = { rgb, alpha, size, size };
    float c = bx - *x;
    vdisc(&t, c, by - *y, V_BADGE_R, lv_color_to_u16(lv_color_hex(SPRITES_VOICE_RGB)));
    vmic(&t, c, by - *y, 0xFFFF);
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
    if (!on) s_ov_reset = true;   // next frames clear whole rows (both buffers)
    else memset(s_vhist, 0, sizeof(s_vhist));
    s_voice_on = on;
}

void sprites_voice_render(uint16_t *rgb, uint8_t *alpha, int w, int h, int ox, int oy)
{
    memset(alpha, 0, (size_t)w * h);
    vtarget_t t = { rgb, alpha, w, h };
    voice_draw(&t, 233.0f - ox, 233.0f - oy, 233.0f - V_INSET);
}

static void stamp_overlay(uint8_t *buf, int w, int h)
{
    if (s_voice_on) {
        vtarget_t t = { (uint16_t *)buf, NULL, w, h };
        // full-height sets fill the glass; narrower ones get the arc on their own edge
        voice_draw(&t, w / 2.0f, h / 2.0f, (w < h ? w : h) / 2.0f - V_INSET);
    }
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


// ------------------------------------------------------------ state glow
//
// A soft glow in the state's colour around the edge of the glass, behind the
// pal (only black pixels are painted), cross-fading over ~0.3 s when the state
// changes instead of snapping (muse learnings item 3, 9 Dec).
#define GLOW_W    30        // px in from the edge
#define GLOW_PEAK 0.55f     // brightness at the very edge
#define GLOW_FADE_US 300000
static uint8_t *s_glow_a;   // alpha 0..32 for each pixel of the band, row by row
static int16_t *s_glow_sp;  // per row: left x0, x1, right x0, x1
static int s_glow_w, s_glow_h;
static float s_glow_rgb[3], s_glow_from[3], s_glow_to[3];
static int64_t s_glow_t0;
static sprite_state_t s_glow_state = SPR_COUNT;

static uint32_t glow_rgb_of(sprite_state_t st)
{
    switch (st) {
    case SPR_IDLE:      return 0x6E5AA8;   // soft lavender
    case SPR_LISTENING: return SPRITES_VOICE_RGB;
    case SPR_THINKING:  return 0xE0A040;   // warm amber
    case SPR_WORKING:   return 0x3FB8B0;   // teal
    default:            return 0;          // no glow
    }
}

static bool glow_build(int w, int h)
{
    if (s_glow_a && s_glow_w == w && s_glow_h == h) return true;
    heap_caps_free(s_glow_a); heap_caps_free(s_glow_sp);
    s_glow_a = NULL; s_glow_sp = heap_caps_malloc((size_t)h * 4 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!s_glow_sp) return false;
    float r = (w < h ? w : h) / 2.0f, ri = r - GLOW_W, cx = w / 2.0f, cy = h / 2.0f;
    size_t n = 0;
    for (int y = 0; y < h; y++) {
        float dy = y + 0.5f - cy, dy2 = dy * dy;
        int16_t *sp = s_glow_sp + 4 * y;
        if (dy2 >= r * r) { sp[0] = sp[1] = sp[2] = sp[3] = 0; continue; }
        int xo = (int)sqrtf(r * r - dy2), xi = dy2 < ri * ri ? (int)sqrtf(ri * ri - dy2) : 0;
        sp[0] = (int16_t)(cx - xo < 0 ? 0 : cx - xo); sp[1] = (int16_t)(cx - xi);
        sp[2] = (int16_t)(cx + xi); sp[3] = (int16_t)(cx + xo > w ? w : cx + xo);
        n += (sp[1] - sp[0]) + (sp[3] - sp[2]);
    }
    s_glow_a = heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM);
    if (!s_glow_a) return false;
    size_t k = 0;
    for (int y = 0; y < h; y++) {
        int16_t *sp = s_glow_sp + 4 * y;
        float dy = y + 0.5f - cy;
        for (int part = 0; part < 2; part++)
            for (int x = sp[2 * part]; x < sp[2 * part + 1]; x++) {
                float dx = x + 0.5f - cx, d = r - sqrtf(dx * dx + dy * dy);   // px in from the edge
                float t = d <= 0 ? 1.0f : d >= GLOW_W ? 0.0f : 1.0f - d / GLOW_W;
                s_glow_a[k++] = (uint8_t)(t * t * GLOW_PEAK * 32.0f + 0.5f);
            }
    }
    s_glow_w = w; s_glow_h = h;
    return true;
}

// true if anything was painted (the rows then need a full wipe next time)
static bool stamp_glow(uint8_t *buf, int w, int h, sprite_state_t st)
{
    int64_t now = esp_timer_get_time();
    if (st != s_glow_state) {   // start a cross-fade from wherever the colour is now
        uint32_t to = glow_rgb_of(st);
        for (int c = 0; c < 3; c++) { s_glow_from[c] = s_glow_rgb[c]; s_glow_to[c] = (to >> (16 - 8 * c)) & 0xFF; }
        s_glow_t0 = now;
        s_glow_state = st;
    }
    float f = (now - s_glow_t0) / (float)GLOW_FADE_US;
    if (f > 1) f = 1;
    f = f * f * (3 - 2 * f);   // ease in and out
    for (int c = 0; c < 3; c++) s_glow_rgb[c] = s_glow_from[c] + (s_glow_to[c] - s_glow_from[c]) * f;
    if (s_glow_rgb[0] + s_glow_rgb[1] + s_glow_rgb[2] < 3) return false;
    if (!glow_build(w, h)) return false;
    uint16_t lut[33];
    for (int a = 0; a <= 32; a++)
        lut[a] = lv_color_to_u16(lv_color_make((uint8_t)(s_glow_rgb[0] * a / 32), (uint8_t)(s_glow_rgb[1] * a / 32),
                                               (uint8_t)(s_glow_rgb[2] * a / 32)));
    uint16_t *px = (uint16_t *)buf;
    const uint8_t *al = s_glow_a;
    for (int y = 0; y < h; y++) {
        const int16_t *sp = s_glow_sp + 4 * y;
        uint16_t *row = px + (size_t)y * w;
        for (int part = 0; part < 2; part++)
            for (int x = sp[2 * part]; x < sp[2 * part + 1]; x++, al++)
                if (*al && row[x] == 0) row[x] = lut[*al];
    }
    return true;
}

// ------------------------------------------------------- quick-ask stills
//
// While a quick ask runs on home (SPRITES_HOLD_TALK), Wi-Fi is busy and the
// card stays idle: the listening and thinking poses come from their first
// frames, loaded into PSRAM beforehand, and the voice bars move by stamping
// the shown frame again.
static uint8_t *load_still_file(const char *path, int *w, int *h, bool player);
static uint8_t *s_talk_still[2];          // SPR_LISTENING, SPR_THINKING
static char s_talk_still_dir[64];
static sprite_state_t s_still_shown = SPR_COUNT;

static void load_talk_stills(void)
{
    if (!strcmp(s_talk_still_dir, s_dir)) return;   // this pal's are loaded
    strlcpy(s_talk_still_dir, s_dir, sizeof(s_talk_still_dir));
    static const sprite_state_t st[2] = { SPR_LISTENING, SPR_THINKING };
    for (int i = 0; i < 2; i++) {
        heap_caps_free(s_talk_still[i]);
        char path[96];
        int w = 0, h = 0;
        snprintf(path, sizeof(path), "%s/%s.bin", s_talk_still_dir, NAMES[st[i]]);
        s_talk_still[i] = load_still_file(path, &w, &h, true);
        if (s_talk_still[i] && (w != s_w || h != s_h)) {
            heap_caps_free(s_talk_still[i]);
            s_talk_still[i] = NULL;
        }
    }
    ESP_LOGI(TAG, "quick-ask stills: listening %s, thinking %s",
             s_talk_still[0] ? "yes" : "no", s_talk_still[1] ? "yes" : "no");
}

static void spans_full(int slot)   // the next unpack into this buffer clears whole rows
{
    for (int y = 0; s_span[slot] && y < s_h; y++) { s_span[slot][2 * y] = 0; s_span[slot][2 * y + 1] = s_w; }
}

static void show_slot(int slot)
{
    lv_image_set_src(s_img, &s_dsc[slot]);
    lv_obj_invalidate(s_img);
    // mirrors: ask the parent (an image with no picture yet has no size, so it never looks visible)
    for (int m = 0; m < 2; m++)
        if (s_mirror[m] && lv_obj_is_visible(lv_obj_get_parent(s_mirror[m]))) lv_image_set_src(s_mirror[m], &s_dsc[slot]);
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
        show_slot(*slot);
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

static void player_task(void *arg)
{
    sprite_state_t cur = SPR_COUNT;
    bool cur_low = false;
    sprite_hdr_t h = {0};
    FILE *f = NULL;
    vplay_t *vid = NULL;
    uint16_t *fade_from = NULL;   // last picture of the previous state, blended out over ~0.3 s
    int fade_left = 0;   // this row as video (CONFIG_PUFFS_VIDEO_PALS), when the pal has a clip
    int frame = 0, slot = 0;
    size_t frame_bytes = (size_t)s_w * s_h * 2;
    for (;;) {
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
        if (s_paused || held()) {
            // a persistent hold (a panel, the chat, a quick ask): no card reads
            // for a while, so the internal DMA read buffer goes back to Wi-Fi
            if ((s_hold & ~7u) && bounce) {
                heap_caps_free(bounce);
                bounce = NULL;
            }
            if (!s_paused && s_hold == SPRITES_HOLD_TALK) {
                talk_step(&slot);
                vTaskDelay(pdMS_TO_TICKS(30));   // ~30 fps bars (was 80 ms: ~10 fps, owner 9 Dec)
                continue;
            }
            vTaskDelay(pdMS_TO_TICKS(s_paused ? 100 : 20));
            continue;
        }
        s_still_shown = SPR_COUNT;
        load_talk_stills();   // once per pal, while the card is free
        sprite_state_t want = s_want;
        // gestures stand in for idle while a reply shows: a new one at each loop's end
        static sprite_state_t gest = SPR_COUNT, last_gest = SPR_COUNT;
        if (!s_gest_on || want != SPR_IDLE) gest = SPR_COUNT;
        else if (gest == SPR_COUNT || (cur == gest && frame >= h.frames)) {
            gest = next_gesture(last_gest);
            if (gest == SPR_IDLE) gest = SPR_COUNT;   // the pal has none
            else last_gest = gest;
        }
        if (gest != SPR_COUNT) want = gest;
        bool low = s_low_color;
        if (want != cur || !f || (want == SPR_SLEEP && low != cur_low) || s_reopen) {
            s_reopen = false;
            cur_low = low;
            // a new state (not the first): fade from the picture on screen now
            if (cur != SPR_COUNT && want != cur && s_buf[slot ^ 1]) {
                if (!fade_from) fade_from = heap_caps_malloc((size_t)s_w * s_h * 2, MALLOC_CAP_SPIRAM);
                if (fade_from) { memcpy(fade_from, s_buf[slot ^ 1], (size_t)s_w * s_h * 2); fade_left = FADE_FRAMES; }
            }
            if (f) fclose(f);
            vplay_close(vid);
            vid = NULL;
            f = open_state(want, &h);
            if (!f && want != SPR_IDLE) f = open_state(SPR_IDLE, &h);   // missing row: idle
            cur = want;
            frame = 0;
#if CONFIG_PUFFS_VIDEO_PALS
            if (f && !(cur == SPR_SLEEP && low)) {   // the 8-color sleep loop stays frames
                char vp[96];
                // clips are named v<size>-<state>.bin so the Wi-Fi upload takes them
#if CONFIG_PUFFS_VIDEO_LIGHT
                if (s_light_vid && cur != SPR_SLEEP) {   // the pal on white, if it has it
                    snprintf(vp, sizeof(vp), "%s/v%d-%s-light.bin", s_dir, CONFIG_PUFFS_VIDEO_SIZE, NAMES[cur]);
                    vid = vplay_open(vp);
                }
#endif
                if (!vid) {
                    snprintf(vp, sizeof(vp), "%s/v%d-%s.bin", s_dir, CONFIG_PUFFS_VIDEO_SIZE, NAMES[cur]);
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
            ok = s_stage && s_span[0] && s_span[1] && src_read(fd, &len, 4) == 4 && len <= (size_t)s_w * s_h * 2 + s_h * 4 &&
                 src_read(fd, s_stage, len) == len && unpack_rows(s_stage, len, slot, s_w, s_h);
        } else {
            got = src_read(fd, s_buf[slot], frame_bytes);
            ok = got == frame_bytes;
        }
        loop_read_us += esp_timer_get_time() - r0;
        n_loop_read++;
        if (!ok) {
            fclose(f);
            f = NULL;
            continue;
        }
        if (fade_left > 0 && fade_from) {
            blend565((uint16_t *)s_buf[slot], fade_from, (size_t)s_w * s_h, fade_left * 32 / (FADE_FRAMES + 1));
            for (int y = 0; s_span[slot] && y < s_h; y++) { s_span[slot][2 * y] = 0; s_span[slot][2 * y + 1] = s_w; }
            if (--fade_left == 0) { heap_caps_free(fade_from); fade_from = NULL; }
        }
        bool glowed = !s_low_color && stamp_glow(s_buf[slot], s_w, s_h, cur);
        if (glowed && !(s_ov_on || s_r2_on || s_voice_on)) spans_full(slot);
        if (s_ov_on || s_r2_on || s_voice_on) {
            stamp_overlay(s_buf[slot], s_w, s_h);
            // the ring, band and arc sit outside the pal's own row spans: mark
            // the rows whole, so the next frame in this buffer wipes them even
            // if the overlay is gone by then (a green cap stayed at the bottom
            // after Recording went off, 9 Dec)
            spans_full(slot);
        }
        bsp_display_lock(-1);
        show_slot(slot);
        bsp_display_unlock();
        slot ^= 1;
        frame++;
        TickType_t period = pdMS_TO_TICKS(h.loop_ms / h.frames);
        vTaskDelayUntil(&t0, period ? period : 1);   // if the card is slow, it just plays slower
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
    if (ok && hd.version == 2) {
        uint32_t len = 0;
        stage = heap_caps_malloc(bytes + hd.h * 4, MALLOC_CAP_SPIRAM);
        ok = stage && read(fd, &len, 4) == 4 && len <= bytes + hd.h * 4 && read_all_b(fd, stage, len, player) == len;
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
uint8_t *sprites_load_still(const char *pal, int *w, int *h)
{
    if (!storage_ready()) return NULL;
    char path[96];
    snprintf(path, sizeof(path), "/sdcard/puffs/sprites/%s/idle.bin", pal);
    return load_still_file(path, w, h, false);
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
    xTaskCreatePinnedToCoreWithCaps(player_task, "sprites", 8192, NULL, 4, NULL, 1, MALLOC_CAP_SPIRAM);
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
