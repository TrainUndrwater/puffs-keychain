// camplay.c: camera clips that play, a frame at a time (camplay.h says how)
#include "camplay.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "bsp/esp-bsp.h"
#include "cam_alert_logic.h"
#include "talk.h"
#include "watch.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "esp_jpeg_dec.h"
#include "storage.h"
#include "sync.h"
#include "perf.h"

static const char *TAG = "camplay";
#define GAP_MS 50    // the Mac's frames are 0.1 s apart; played at 2x so it reads as motion (owner, 19 Dec 12:48 PM: "play the frames more quickly")
#define THUMB_PX 72
// Full-size frames come as JPEGs (~20 KB, decoded here in a few tens of ms) instead of 166 KB of
// raw pixels, which arrived at about half a frame a second (owner, 18 Dec 10:56 AM). An older
// event or bridge without them: the raw frames, as before.
#define JPG_MAX (128 * 1024)   // a 352 px still at q3 can pass 64 KB

static SemaphoreHandle_t s_mu;
static void (*s_wake)(void);   // the watch worker: fetch now, not at its next half-second look
void camplay_set_wake(void (*fn)(void)) { s_wake = fn; }
static struct {
    // the display lock's: what's on screen
    lv_obj_t *img, *track, *fill, *ring;
    const void *restore;
    lv_image_dsc_t dsc[2];
    uint16_t *px[2];      // px[k] backs dsc[k]; NULL while the worker has it
    int front;            // -1 until the first frame lands
    // s_mu's
    char id[24];
    int side, gen, next, n, loops, ready, passes;   // passes: times round (a looping player)   // ready: the buffer index waiting for the screen, else -1
    bool on;
    uint16_t *held;       // the buffer the worker is filling (it frees it if the clip stopped meanwhile)
    bool raw;             // this clip has no JPEG frames (an older event): raw ones
    int64_t due;
    bool still;           // one picture (CAMPLAY_STILL): f=still, shown, then it stops
    int saved;            // frames 0..saved-1 of this pass written to the SD card as they came from the Mac
    int64_t pass_t0;      // when this pass's first frame was asked for
    int pass_ms;          // its frames' fetch + decode time, summed (the fps log)
} s;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void lock(void) { if (!s_mu) s_mu = xSemaphoreCreateMutex(); xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }

static void release(bool put_back)   // display lock held: the clip stops, its buffers go
{
    if (s.img && put_back) {
        lv_obj_remove_event_cb_with_user_data(s.img, NULL, &s);
        lv_image_set_src(s.img, s.restore);
    }
    s.img = s.track = s.fill = s.ring = NULL;
    lock();
    s.on = false;
    s.gen++;
    s.ready = -1;
    for (int k = 0; k < 2; k++) {   // the one the worker holds, it frees itself (gen moved on)
        if (s.px[k] && s.px[k] != s.held) heap_caps_free(s.px[k]);
        s.px[k] = NULL;
    }
    s.front = -1;
    unlock();
}

static void deleted_cb(lv_event_t *e)   // the image is going: so does the clip (nothing to put back)
{
    if (lv_event_get_target(e) == s.img) { s.img = NULL; release(false); }
}

static int s_retry;   // tries of the same frame from the Mac (camplay_fetch)

void camplay_start(lv_obj_t *img, const char *id, camplay_size_t size, const void *restore, int loops)
{
    if (!img || !id || !*id) return;
    s_retry = 0;
    // a card's little thumbnail never takes over a big clip that's playing (one at a time)
    lock();
    bool big = s.on && s.side >= CAM_STILL_PX && !s.still && s.img;   // the full pair, or its 352 px fallback
    unlock();
    if (size == CAMPLAY_THUMB && big) return;
    release(true);
    int side = size == CAMPLAY_FULL ? CAM_ALERT_PX : size == CAMPLAY_STILL ? CAM_STILL_PX : THUMB_PX;
    int bufs = size == CAMPLAY_STILL ? 1 : 2;
    size_t free_now = heap_caps_get_free_size(MALLOC_CAP_SPIRAM), largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    if (side == CAM_ALERT_PX && !camplay_fits(free_now, largest, side, bufs)) {   // over Music, say
        ESP_LOGW(TAG, "%s: PSRAM free %u KB (largest %u KB): 352 px buffers", id, (unsigned)(free_now / 1024), (unsigned)(largest / 1024));
        side = CAM_STILL_PX;
    }
    if (!camplay_fits(free_now, largest, side, bufs)) {
        ESP_LOGW(TAG, "%s: PSRAM free %u KB: no clip, the still stays", id, (unsigned)(free_now / 1024));
        return;
    }
    size_t bytes = (size_t)side * side * 2;
    // 16-byte aligned: the JPEG decoder writes straight into them. A still needs one.
    uint16_t *a = heap_caps_aligned_alloc(16, bytes + 16, MALLOC_CAP_SPIRAM);
    uint16_t *b = size == CAMPLAY_STILL ? NULL : heap_caps_aligned_alloc(16, bytes + 16, MALLOC_CAP_SPIRAM);
    if (a && !b && size == CAMPLAY_FULL) {   // PSRAM tight (19 Dec 2:24 PM: the still showed, the clip never
        // started): play from one buffer rather than not at all; a frame may tear while it decodes
        ESP_LOGW(TAG, "%s: one buffer only (PSRAM largest %u KB)", id, (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        perf_note("{\"k\":\"camplay_onebuf\",\"psram_largest_kb\":%u}", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    } else if (!a || (!b && size != CAMPLAY_STILL)) {
        heap_caps_free(a); heap_caps_free(b);
        ESP_LOGW(TAG, "%s: no room to play (%u KB; PSRAM largest %u KB)", id, (unsigned)(2 * bytes / 1024),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        perf_note("{\"k\":\"camplay_noroom\",\"psram_largest_kb\":%u}", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        return;
    }
    s.img = img;
    s.restore = restore;
    for (int k = 0; k < 2; k++)
        s.dsc[k] = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = side, .h = side, .stride = side * 2 },
            .data_size = bytes, .data = NULL };
    s.px[0] = a; s.px[1] = b;
    s.dsc[0].data = (const uint8_t *)a; s.dsc[1].data = (const uint8_t *)b;
    s.front = -1;
    lv_obj_add_event_cb(img, deleted_cb, LV_EVENT_DELETE, &s);
    lock();
    snprintf(s.id, sizeof(s.id), "%s", id);
    s.side = side;
    s.raw = size == CAMPLAY_THUMB;   // thumbnails stay raw (10 KB)
    s.still = size == CAMPLAY_STILL;
    s.next = 0;
    s.n = 0;
    s.loops = loops;
    s.passes = 0;
    s.ready = -1;
    s.on = true;
    s.due = 0;
    s.saved = 0;
    unlock();
    if (s_wake) s_wake();   // the first frame now: the worker could be asleep for up to 0.5 s (18 Dec 1:25 PM, "laggy")
    ESP_LOGI(TAG, "%s playing at %d px%s", id, side, loops ? "" : ", until it goes");
}

bool camplay_playing(const lv_obj_t *img) { return img && img == s.img; }
void camplay_stop(lv_obj_t *img)
{
    if (!img || img != s.img) return;
    lv_obj_remove_event_cb_with_user_data(img, NULL, &s);
    lv_image_set_src(img, NULL);   // its buffers go: the caller puts its own picture back
    release(false);
}

int camplay_wait_ms(void)
{
    lock();
    int ms = 500;
    if (s.on && !s.held && s.ready < 0) {
        int64_t d = s.due - now_ms();
        ms = d < 20 ? 20 : d > 500 ? 500 : (int)d;
    }
    unlock();
    return ms;
}

static uint8_t *s_jpg;   // the JPEG as it comes in (only the worker uses it); freed after a minute unused
static int64_t s_jpg_used;   // when the worker last read or decoded a JPEG (ms)

#define CAMDIR STORAGE_ROOT "/puffs/cams"
static bool jpg_buf(void) { s_jpg_used = now_ms(); if (!s_jpg) s_jpg = heap_caps_malloc(JPG_MAX, MALLOC_CAP_SPIRAM); return s_jpg != NULL; }

// frame i of id from the card into s_jpg: its length, 0 if the card doesn't have it
static int card_read(const char *id, int i)
{
    if (!storage_ready() || !cam_alert_id_ok(id) || !jpg_buf()) return 0;
    char p[96];
    snprintf(p, sizeof(p), CAMDIR "/%s/%02d.jpg", id, i);
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    int n = (int)fread(s_jpg, 1, JPG_MAX, f);
    fclose(f);
    return n;
}
// the frame count once the whole clip is on the card (its "done" file: when, how many), else -1
static int card_frames(const char *id, long long *at)
{
    char p[96];
    snprintf(p, sizeof(p), CAMDIR "/%s/done", id);
    FILE *f = storage_ready() ? fopen(p, "r") : NULL;
    if (!f) return -1;
    long long t = 0;
    int n = -1;
    if (fscanf(f, "%lld %d", &t, &n) != 2) n = -1;
    fclose(f);
    if (at) *at = t;
    return n;
}

// A frame that came from the Mac goes onto the card as it plays (do it once: Messages, a replay or
// the stack's card then reads the card, not the Wi-Fi; owner, 18 Dec 1:25 PM "still a bit laggy")
static bool card_write(const char *id, int i, const uint8_t *jpg, int n)
{
    if (!storage_ready() || !cam_alert_id_ok(id)) return false;
    char dir[64], p[160], tmp[168];
    mkdir(CAMDIR, 0775);
    snprintf(dir, sizeof(dir), CAMDIR "/%s", id);
    mkdir(dir, 0775);
    snprintf(p, sizeof(p), "%s/%02d.jpg", dir, i);
    snprintf(tmp, sizeof(tmp), "%s.part", p);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(jpg, 1, n, f) == (size_t)n;
    fclose(f);
    if (!ok || rename(tmp, p) != 0) { unlink(tmp); return false; }
    return true;
}
static void card_done(const char *id, int n);
// The alert's still on the card (owner, 18 Dec 6:19 PM "Preloading must happen"): saved as it
// arrives, so Messages reads it from the card and never waits on the Mac. Kept 48 h like clips.
#define STILL_I 99   // its file: 99.jpg beside a clip's 00.jpg...
int camplay_still_read(const char *id, uint8_t *buf, int cap)
{
    if (!buf || !storage_ready() || !cam_alert_id_ok(id)) return 0;
    char p[96];
    snprintf(p, sizeof(p), CAMDIR "/%s/%02d.jpg", id, STILL_I);
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    int n = (int)fread(buf, 1, cap, f);
    fclose(f);
    return n;
}
bool camplay_still_save(const char *id, const uint8_t *jpg, int n)
{
    if (n <= 4 || !card_write(id, STILL_I, jpg, n)) return false;
    if (card_frames(id, NULL) < 0) card_done(id, 0);   // dated, so the hourly prune keeps it 48 h
    return true;
}
static void card_done(const char *id, int n)
{
    char p[96];
    snprintf(p, sizeof(p), CAMDIR "/%s/done", id);
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "%lld %d\n", (long long)time(NULL), n); fclose(f); }
}

// ids already on the card (or tried: an older event with no JPEGs on the Mac), so a pass is cheap
#define KNOWN 16
static char s_known[KNOWN][24];
static int s_known_at;
static bool known(const char *id)
{
    for (int k = 0; k < KNOWN; k++) if (!strcmp(s_known[k], id)) return true;
    return false;
}
static void remember(const char *id) { snprintf(s_known[s_known_at], sizeof(s_known[0]), "%s", id); s_known_at = (s_known_at + 1) % KNOWN; }

bool camplay_cached(const char *id)   // any task: the clip is on the card (camplay_cache finished)
{
    if (!id || !*id) return false;
    lock();
    bool k = known(id);
    unlock();
    return k;
}

void camplay_cache(const char *id)
{
    if (!id || !cam_alert_id_ok(id) || known(id) || !storage_ready() || !sync_connected() || talk_busy() || !jpg_buf()) return;
    if (card_frames(id, NULL) > 0) { remember(id); return; }   // 0: only the still is there so far
    char dir[64], p[160], tmp[168], path[80];
    mkdir(CAMDIR, 0775);
    snprintf(dir, sizeof(dir), CAMDIR "/%s", id);
    mkdir(dir, 0775);
    int64_t t0 = now_ms();
    int i = 0;
    for (; i < 100; i++) {
        if (talk_busy()) return;   // an ask has the Wi-Fi: carry on next time
        snprintf(path, sizeof(path), "/camera/frame?id=%s&i=%d&f=jpg", id, i);
        int st = 0;
        int n = watch_request_st(path, (char *)s_jpg, JPG_MAX, 4000, &st);
        if (n <= 4 || s_jpg[0] != 0xFF || s_jpg[1] != 0xD8) {
            // only the Mac saying "no such frame" ends the clip. A timeout or a dropped answer is not
            // the end (19 Dec 1:14 PM: the carport clip never moved; a short pass was kept as the clip)
            if (st == 404) break;
            ESP_LOGW(TAG, "%s: clip to the card stopped at frame %d (status %d): next poke tries again", id, i, st);
            perf_note("{\"k\":\"camcache_fail\",\"frame\":%d,\"status\":%d}", i, st);
            return;
        }
        snprintf(p, sizeof(p), "%s/%02d.jpg", dir, i);
        snprintf(tmp, sizeof(tmp), "%s.part", p);
        FILE *f = fopen(tmp, "wb");
        if (!f) return;
        bool ok = fwrite(s_jpg, 1, n, f) == (size_t)n;
        fclose(f);
        if (!ok || rename(tmp, p) != 0) { unlink(tmp); return; }
    }
    // no frames yet: the Mac can send the still before the clip is made (faster alerts, 19 Dec), so
    // its next poke tries again; never remembered as done with nothing
    if (i == 0) { rmdir(dir); return; }
    remember(id);
    card_done(id, i);
    ESP_LOGI(TAG, "%s: %d frames on the card in %d ms", id, i, (int)(now_ms() - t0));
}

static void rm_dir(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char p[320];
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        unlink(p);
    }
    closedir(d);
    rmdir(dir);
}

// the screen pass's Nest player step when no camera alert is in the stack (5:39 PM: both steps refused): the
// newest whole clip on the card; false if none
bool camplay_newest_cached(char *out, size_t n)
{
    if (!storage_ready()) return false;
    DIR *d = opendir(CAMDIR);
    if (!d) return false;
    struct dirent *e;
    long long best = -1;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || strlen(e->d_name) > 20) continue;
        long long at = 0;
        if (card_frames(e->d_name, &at) > 0 && at > best && cam_alert_id_ok(e->d_name)) { best = at; strlcpy(out, e->d_name, n); }
    }
    closedir(d);
    return best >= 0;
}

void camplay_cache_prune(void)
{
    time_t now = time(NULL);
    if (now < 1700000000 || !storage_ready()) return;   // no clock yet: nothing can be judged old
    DIR *d = opendir(CAMDIR);
    if (!d) return;
    struct dirent *e;
    char dir[64];
    int gone = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || strlen(e->d_name) > 20) continue;
        long long at = 0;
        int n = card_frames(e->d_name, &at);
        lock();
        bool playing = s.on && !strcmp(s.id, e->d_name);
        unlock();
        // older than 48 h, or half-saved and not being saved now (it starts again if still an alert)
        if (!playing && ((n >= 0 && at > 0 && now - at > CAMPLAY_KEEP_S) || (n < 0 && !known(e->d_name)))) {
            snprintf(dir, sizeof(dir), CAMDIR "/%s", e->d_name);
            rm_dir(dir);
            gone++;
        }
    }
    closedir(d);
    if (gone) ESP_LOGI(TAG, "%d camera clips off the card (older than 48 h)", gone);
}

bool camplay_busy(void) { lock(); bool on = s.on; unlock(); return on; }
// Keeps the screen awake (main.c): a clip that plays a set number of times, or a looping one (the
// player you opened) for its first CAMPLAY_AWAKE_PASSES times round; after that the screen times out
// as usual and sleep ends the loop (cam_alert.c), so it never runs on forever under the Z's
bool camplay_holds_awake(void) { lock(); bool on = s.on && (s.loops || s.passes < CAMPLAY_AWAKE_PASSES); unlock(); return on; }

// JPEG -> RGB565 (little-endian, as LVGL draws it) into px; false if it isn't one we can use.
// The decoder's own RGB565 output came out wrong on the glass (owner's photo, 18 Dec 12:39 PM:
// orange as yellow, grey as purple, a pink dot grid; the Mac's frames were right). So it decodes
// to plain RGB888, 8 or 16 lines at a time into a small buffer (~14 KB), and we pack 565 ourselves.
static uint8_t *s_blk;
static int s_blk_len;
// One decoder for every frame (memory audit 19 Dec): opening it per frame took its tables from internal
// RAM 10+ times a second during a clip. Kept while in use, closed with s_jpg after a minute idle.
static jpeg_dec_handle_t s_dec;
static bool decode_sz(const uint8_t *in, int len, uint16_t *px, int side, int *got_side);
static bool decode(const uint8_t *in, int len, uint16_t *px, int side) { return decode_sz(in, len, px, side, NULL); }
// got_side: also takes a CAM_STILL_PX frame into a bigger buffer (clips saved before 19 Dec)
static bool decode_sz(const uint8_t *in, int len, uint16_t *px, int side, int *got_side)
{
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB888;
    cfg.block_enable = true;
    s_jpg_used = now_ms();
    if (!s_dec && jpeg_dec_open(&cfg, &s_dec) != JPEG_ERR_OK) {
        s_dec = NULL;
        ESP_LOGW(TAG, "JPEG decoder wouldn't open (internal free %u, largest %u)",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        perf_note("{\"k\":\"camdecode_fail\",\"iram_largest\":%u}", (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        return false;
    }
    jpeg_dec_handle_t h = s_dec;
    jpeg_dec_io_t io = { .inbuf = (uint8_t *)in, .inbuf_len = len };
    jpeg_dec_header_info_t info;
    int need = 0, count = 0;
    bool hdr = jpeg_dec_parse_header(h, &io, &info) == JPEG_ERR_OK;
    if (hdr && got_side && info.width == CAM_STILL_PX && info.height == CAM_STILL_PX && side > CAM_STILL_PX) side = CAM_STILL_PX;
    if (got_side) *got_side = side;
    bool ok = hdr && info.width == side && info.height == side &&
              jpeg_dec_get_outbuf_len(h, &need) == JPEG_ERR_OK && need > 0 &&
              jpeg_dec_get_process_count(h, &count) == JPEG_ERR_OK && count > 0;
    if (ok && need > s_blk_len) {   // once, at the biggest frame's size, in PSRAM (19 Dec 1:14 PM: a 464 px
        // clip after a 352 px still needed a bigger block; jpeg_calloc_align put ~22 KB in internal RAM,
        // whose largest free block was ~7 KB, so every clip frame failed and the still never moved)
        if (s_blk) heap_caps_free(s_blk);
        int big = CAM_ALERT_PX * 16 * 3;   // 16 lines of the biggest frame, RGB888
        if (need > big) big = need;
        s_blk = heap_caps_aligned_calloc(16, 1, big, MALLOC_CAP_SPIRAM);
        s_blk_len = s_blk ? big : 0;
        ok = s_blk != NULL;
        if (!ok) ESP_LOGW(TAG, "no %d bytes for the JPEG block", big);
    }
    size_t at = 0, total = (size_t)side * side;
    for (int k = 0; ok && k < count; k++) {
        io.outbuf = s_blk;
        if (jpeg_dec_process(h, &io) != JPEG_ERR_OK) { ok = false; break; }
        const uint8_t *c = s_blk;
        for (int n = io.out_size / 3; n > 0 && at < total; n--, c += 3)
            px[at++] = (uint16_t)(((c[0] & 0xF8) << 8) | ((c[1] & 0xFC) << 3) | (c[2] >> 3));
    }
    if (!ok) { jpeg_dec_close(h); s_dec = NULL; }   // a bad frame: a fresh decoder next time
    return ok && at == total;
}

bool camplay_decode_still(const uint8_t *jpg, int len, uint16_t *px)
{
    return jpg && px && len > 4 && jpg[0] == 0xFF && jpg[1] == 0xD8 && decode(jpg, len, px, CAM_STILL_PX);
}

// a minute with no JPEG read or decoded and no clip on: the 128 KB in-buffer, the block and the decoder go
// (made again in a few ms by the next still or clip). Worker only, like everything that uses them.
static void idle_release(void)
{
    if ((!s_jpg && !s_dec && !s_blk) || !camplay_idle_release_due(s.on, now_ms() - s_jpg_used)) return;
    if (s_dec) { jpeg_dec_close(s_dec); s_dec = NULL; }
    heap_caps_free(s_jpg); s_jpg = NULL;
    heap_caps_free(s_blk); s_blk = NULL; s_blk_len = 0;
    ESP_LOGI(TAG, "a minute idle: JPEG buffers and decoder released");
}

void camplay_fetch(void)
{
    idle_release();
    if (talk_busy()) return;   // an ask has the Wi-Fi: the picture holds still
    lock();
    int k = s.front < 0 || !s.px[1] ? 0 : 1 - s.front;   // one buffer (PSRAM tight): always 0
    if (!s.on || s.held || s.ready >= 0 || now_ms() < s.due || !s.px[k]) { unlock(); return; }
    uint16_t *px = s.held = s.px[k];
    int gen = s.gen, i = s.next, side = s.side;
    bool raw = s.raw;
    char id[24];
    snprintf(id, sizeof(id), "%s", s.id);
    unlock();
    int64_t t0 = now_ms();
    int want = side * side * 2, got = -1, fside = side;
    char path[80];
    bool from_card = false;
    bool still = s.still;
    if (still && jpg_buf()) {   // the alert's one sharp picture (owner, 18 Dec 5:21 PM)
        snprintf(path, sizeof(path), "/camera/frame?id=%s&f=still", id);
        int n = watch_request(path, false, (char *)s_jpg, JPG_MAX, 4000);
        if (n > 4 && decode(s_jpg, n, px, side)) got = want;
        raw = false;
    } else if (!raw && jpg_buf()) {
        int n = card_read(id, i);   // the SD card first: no wait on the Mac
        if (n > 4 && decode_sz(s_jpg, n, px, side, &fside)) {
            got = want; from_card = true;
            lock();
            if (gen == s.gen && s.saved == i) s.saved = i + 1;
            unlock();
        }
        else if (n == 0 && i > 0 && card_frames(id, NULL) == i) got = -1;   // past the clip's end
        else {
            snprintf(path, sizeof(path), "/camera/frame?id=%s&i=%d&f=jpg", id, i);
            int st = 0;
            n = watch_request_st(path, (char *)s_jpg, JPG_MAX, 4000, &st);
            if (n > 4 && s_jpg[0] == 0xFF && s_jpg[1] == 0xD8 && decode_sz(s_jpg, n, px, side, &fside)) {
                got = want;
                if (side == CAM_ALERT_PX && card_write(id, i, s_jpg, n)) {
                    lock();
                    if (gen == s.gen && s.saved == i) s.saved = i + 1;
                    unlock();
                }
            } else if (st != 404 && s_retry < 5) {   // no answer, or a frame that wouldn't decode: the same
                // frame again shortly, never "the clip ended" (19 Dec 1:14 PM: one hiccup made a 1-frame clip)
                s_retry++;
                ESP_LOGW(TAG, "%s: frame %d didn't come (status %d, %d bytes): try %d", id, i, st, n, s_retry);
                perf_note("{\"k\":\"camframe_retry\",\"frame\":%d,\"status\":%d,\"bytes\":%d}", i, st, n);
                lock();
                s.held = NULL;
                bool stale = gen != s.gen;
                if (!stale) s.due = now_ms() + 300;
                unlock();
                if (stale) heap_caps_free(px);   // stopped meanwhile: this buffer is ours to free
                return;
            } else if (i == 0 && st == 404) raw = true;   // no JPEGs for this one (or an older bridge): raw frames
        }
    }
    if (raw) {
        if (side == THUMB_PX) snprintf(path, sizeof(path), "/camera/frame?id=%s&s=thumb&i=%d", id, i);
        else snprintf(path, sizeof(path), "/camera/frame?id=%s&i=%d", id, i);
        got = watch_request(path, false, (char *)px, want + 1, 4000);
    }
    lock();
    s.held = NULL;
    if (gen != s.gen) {   // stopped meanwhile: this buffer is ours to free
        heap_caps_free(px);
        unlock();
        return;
    }
    s.raw = raw;
    if (got == want) {
        s_retry = 0;
        if (i == 0) ESP_LOGI(TAG, "%s: first frame in %d ms (%s)", id, (int)(now_ms() - t0), raw ? "raw" : from_card ? "card" : "jpeg");
        if (i == 0) { s.pass_t0 = t0; s.pass_ms = 0; }
        s.pass_ms += (int)(now_ms() - t0);   // fetch + decode, summed: the clip's real fps at its end
        s.dsc[k].header.w = s.dsc[k].header.h = fside;   // an older clip's 352 px frames in the bigger buffer
        s.dsc[k].header.stride = fside * 2;
        s.dsc[k].data_size = fside * fside * 2;
        s.ready = k;
        s.next = i + 1;
        if (s.n && s.next >= s.n) { s.next = 0; s.passes++; }
        if (s.next == 0 && s.loops && --s.loops == 0) s.on = false;   // held on the last frame
        if (still) s.on = false;   // the still: shown and held
        s.due = t0 + GAP_MS;   // the gap counts from when this frame was asked for: fetching is part of it
    } else if (i > 0) {   // past the last frame: round again
        if (!raw && s.saved == i && card_frames(id, NULL) < 0) {   // every frame came in this pass: the clip's on the card
            card_done(id, i);
            remember(id);
        }
        s.saved = 0;
        s.n = i;
        s.next = 0;
        s.passes++;
        int wall = (int)(now_ms() - s.pass_t0);
        ESP_LOGI(TAG, "%s: %d frames in %d ms (%d fps; fetch+decode %d ms a frame)", id, i, wall,
                 wall > 0 ? i * 1000 / wall : 0, s.pass_ms / i);
        perf_note("{\"k\":\"camclip\",\"frames\":%d,\"ms\":%d,\"fps\":%d,\"frame_ms\":%d,\"side\":%d,\"src\":\"%s\"}",
                  i, wall, wall > 0 ? i * 1000 / wall : 0, s.pass_ms / i, (int)s.dsc[0].header.w, raw ? "raw" : "card/jpeg");   // GET /api/perf
        s.due = now_ms();
        if (s.loops && --s.loops == 0) s.on = false;
    } else {   // no frames at all (an event without a clip): the still stays
        ESP_LOGW(TAG, "%s: no frames (%d bytes)", id, got);
        s.on = false;
    }
    unlock();
}

void camplay_tick(void)
{
    lock();
    bool any = s.ready >= 0;
    unlock();
    if (!any) return;
    bsp_display_lock(-1);
    lock();
    int k = s.ready;
    s.ready = -1;
    unlock();
    if (k >= 0 && s.img) {
        s.front = k;
        lv_image_cache_drop(&s.dsc[k]);   // same picture, new pixels
        lv_image_set_src(s.img, &s.dsc[k]);
        lv_obj_invalidate(s.img);
        if (s.fill) {   // the bar: frames shown out of the clip's (10 until its end is known)
            lock();
            int n = s.n ? s.n : 25, at = s.next ? s.next : n;
            unlock();
            lv_obj_set_width(s.fill, lv_obj_get_width(s.track) * (at > n ? n : at) / n);
        }
        if (s.ring) {   // the rim: how far through the clip (owner, 19 Dec 11:20 AM)
            lock();
            int n = s.n ? s.n : 25, at = s.next ? s.next : n;
            unlock();
            lv_arc_set_angles(s.ring, 0, 360 * (at > n ? n : at) / n);
        }
    }
    bsp_display_unlock();
}

void camplay_set_ring(lv_obj_t *arc) { s.ring = arc; if (arc) lv_arc_set_angles(arc, 0, 0); }
void camplay_set_bar(lv_obj_t *track, lv_obj_t *fill) { s.track = track; s.fill = fill; if (fill) lv_obj_set_width(fill, 0); }

lv_obj_t *camplay_bar(lv_obj_t *parent, int w)
{
    lv_obj_t *t = lv_obj_create(parent);
    lv_obj_remove_style_all(t);
    lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(t, w, 4);
    lv_obj_set_style_radius(t, 2, 0);
    lv_obj_set_style_bg_color(t, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(t, 77, 0);
    lv_obj_t *f = lv_obj_create(t);
    lv_obj_remove_style_all(f);
    lv_obj_remove_flag(f, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(f, 0, 4);
    lv_obj_set_style_radius(f, 2, 0);
    lv_obj_set_style_bg_color(f, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
    return t;
}

// The replay button (owner, 18 Dec 12:40 PM: "too small ... enlarge that from a touch perspective,
// but the user can't actually see it ... if I touch it, the white background"): an invisible hit box
// REPLAY_HIT px bigger on every side holds the visible circle; pressing turns the circle white with a
// dark arrow. A tap is checked here (under 14 px of travel), so a stale drag flag can't eat it.
#define REPLAY_HIT 16
typedef struct { camplay_tap_cb_t on_tap; void *ud; uint32_t bg; lv_opa_t opa; } replay_t;
static lv_point_t s_replay_down;

static void replay_paint(lv_obj_t *hit, bool down)
{
    const replay_t *r = lv_obj_get_user_data(hit);
    lv_obj_t *dot = lv_obj_get_child(hit, 0);
    if (!r || !dot) return;
    lv_obj_set_style_bg_color(dot, down ? lv_color_white() : lv_color_hex(r->bg), 0);
    lv_obj_set_style_bg_opa(dot, down ? LV_OPA_COVER : r->opa, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(dot, 0), down ? lv_color_black() : lv_color_white(), 0);
}

static void replay_event(lv_event_t *e)
{
    lv_obj_t *hit = lv_event_get_current_target(e);
    replay_t *r = lv_obj_get_user_data(hit);
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    if (code == LV_EVENT_PRESSED) {
        if (in) lv_indev_get_point(in, &s_replay_down);
        replay_paint(hit, true);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        replay_paint(hit, false);
        if (code != LV_EVENT_RELEASED || !r || !r->on_tap) return;
        lv_point_t p = s_replay_down;
        if (in) lv_indev_get_point(in, &p);
        if (LV_ABS(p.x - s_replay_down.x) < 14 && LV_ABS(p.y - s_replay_down.y) < 14) {
            r->on_tap(hit, r->ud);
        }
    } else if (code == LV_EVENT_DELETE) {
        lv_free(r);
    }
}

lv_obj_t *camplay_replay_button(lv_obj_t *parent, int size, uint32_t bg, lv_opa_t opa, camplay_tap_cb_t on_tap, void *ud)
{
    replay_t *r = lv_malloc(sizeof(*r));
    if (!r) return NULL;
    *r = (replay_t){ on_tap, ud, bg, opa };
    lv_obj_t *hit = lv_obj_create(parent);   // invisible: only the touch area
    lv_obj_remove_style_all(hit);
    lv_obj_set_size(hit, size + 2 * REPLAY_HIT, size + 2 * REPLAY_HIT);
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(hit, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE |
                            LV_OBJ_FLAG_SCROLL_CHAIN_HOR | LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_set_user_data(hit, r);
    lv_obj_t *b = lv_obj_create(hit);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, size, size);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_center(b);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, size >= 50 ? &lv_font_montserrat_22 : &lv_font_montserrat_16, 0);
    lv_label_set_text(l, LV_SYMBOL_REFRESH);
    lv_obj_center(l);
    replay_paint(hit, false);
    lv_obj_add_event_cb(hit, replay_event, LV_EVENT_ALL, NULL);
    return hit;
}
