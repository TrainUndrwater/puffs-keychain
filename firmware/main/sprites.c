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
#include "home_drawing.h"   // a drawing on home
#include <sys/lock.h>
#include "sprites_lend.h"
#include "bigbuf.h"
#include "mem_rescue.h"
#include "psram_top.h"   // the read-ahead's ring from PSRAM's top (27 Dec creep)
#include "watch.h"   // watch_warm_free: room for the face to come back
#include "mem_note.h"
#include "voicechat_logic.h"   // vc_still_frame
#include "lock_fair_logic.h"
#include "face_clip_logic.h"   // two states that play the same clip
#include "face_pace_logic.h"   // the frame clock, stored change boxes, the per-loop timing line
#include "flushwatch.h"        // flushwatch_mark: when a face refresh's last strip is on the panel
#include "board.h"             // board_te_take: the TE hold's counts (27 Dec)
#include "ui_meas.h"           // the tear meter's face loop line (27 Dec)
#include "te_pace_logic.h"     // te_pace_slow_pct
#include "shot_hold_logic.h"   // a screenshot holds one frame, the Faces preview too (27 Dec)
#include "src/misc/lv_area_private.h"   // lv_area_intersect: the face box less the talking bar's middle
#include "esp_random.h"
#include <sys/stat.h>
#include <dirent.h>   // the boot's fallback face: the card's face folders
#include "vplay.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop (pal re-size)
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "esp_attr.h"   // EXT_RAM_BSS_ATTR: the aligned reader's spare bytes
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "bsp/esp-bsp.h"
#include "storage.h"
#include "sheet_hold_logic.h"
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
#include "face_pal8.h"   // version 3: 8-bit indexed frames (27 Dec)
#include "face_watch_logic.h"   // the face tries again till it's back; the face watch (28 Dec)
#include "ota.h"        // ota_pulling: the face watch never during an install
#include "audio.h"      // audio_note_active: ...a recording
#include "camplay.h"    // camplay_busy: ...a clip
#include "cam_alert.h"  // cam_alert_showing: ...the camera
#include "talk.h"       // talk_busy: ...a quick ask
#include "avatar.h"     // avatar_rest_stage: at rest the frames stop by design
#include "live.h"   // live_keep_free: the call's kept buffers, room for the face to come back
#include "calm_call_logic.h"   // a call live under Messages: the face's return and internal RAM wait (28 Dec)
#include "ui_frost.h"   // ui_frost_face_hole: the talking bar's glass hides the face under its middle (27 Dec)
#include "display/lv_display_private.h"   // a face refresh's areas, top to bottom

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
// 27 Dec: version 3 is 8-bit indexed frames (format 1, face_pal8.h); versions 1 and 2 are RGB565 (format 0)
static bool hdr_kind_ok(const sprite_hdr_t *h)
{
    return ((h->version == 1 || h->version == 2) && h->format == 0) || (h->version == 3 && h->format == 1);
}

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
static int64_t s_first_shown_us;      // when a chosen face's first frame showed
// 27 Dec: a chosen face on its way (at most 3 s: one that can't show doesn't hold others up) or shown under
// FACE_SETTLE_US ago. Voice chat's bake waits on it: its still (~290 KB from the card, ~150-250 ms on the LVGL task)
// read right at the pick held the first frame back (finn 868 ms)
#define FACE_SETTLE_US 1200000
bool sprites_face_settling(void)
{
    int64_t now = esp_timer_get_time();
    return (s_face_new && now - s_face_new_at < 3000000) || (s_first_shown_us && now - s_first_shown_us < FACE_SETTLE_US);
}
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
    if (got != 1 || memcmp(h->magic, "PSPR", 4) || !hdr_kind_ok(h) ||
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
static SemaphoreHandle_t s_card_mu;   // the bounce buffer, the aligned reader and the read-ahead's job (made with the ring)
static void card_lock(void) { if (s_card_mu) xSemaphoreTake(s_card_mu, portMAX_DELAY); }
static void card_unlock(void) { if (s_card_mu) xSemaphoreGive(s_card_mu); }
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
    if (use_bounce) card_lock();   // the read-ahead may be on the bounce buffer
    s_rd_now++;
    size_t got = read_all_inner(fd, dst, n, use_bounce);
    s_rd_now--;
    if (use_bounce) card_unlock();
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
    // these 8 KB again, with a call closing and the JPEG decoder open; internal fell to 6 KB). Without: straight in.
    // A call live: not taken anew (28 Dec 19:06, internal at 11 KB as the face came back mid-call); one held stays
    if (!bounce && calm_iram_take_ok(calm_call_live(live_mem_state())) && iram_room(heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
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

static char s_saved_pal[32];   // (defined with set_pal below; read by the loop line: a "face" show logs every loop)
static int64_t s_loops_until;  // a "face" command: every loop, late frames and the restart read go to the log until then
void sprites_log_loops_for(int ms) { s_loops_until = esp_timer_get_time() + (int64_t)ms * 1000; }
// The idle loop plays most of the time, so when PSRAM has room it is read
// once into memory and played from there: no card reads, so no hitches while
// the card is busy (syncing, recording). Kept only with PSRAM_KEEP_FREE left
// over for Wi-Fi, chat and the rest; otherwise idle streams as before.
#define PSRAM_KEEP_FREE (1536 * 1024)
static char s_pal[24];          // the chosen pal (see "pals" below)
static EXT_RAM_BSS_ATTR char s_real_face[24];   // the last real face, while a drawing is on home (sprites_face)
static char s_prev_pal[24];     // the pal before a size switch (its frames are rebuilt if the new ones don't fit)
static uint16_t s_prev_w, s_prev_h;
static uint8_t *s_idle_mem;     // the whole idle .bin, header included
static size_t s_idle_size, s_idle_pos;
static char s_idle_pal[24];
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
    if (sprites_is_drawing(pal)) return;   // (a still is read once, a moving one five times a second: the card does)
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

// Sector-aligned card reads for the home face (26 Dec, a face at 12.4 fps: "card read 77 ms a frame").
// Packed frames end anywhere, so the stage's refills started mid-sector: FatFs then read the last
// sector of every 8 KB piece on its own (a second card command), and with the bounce buffer at an
// offset that isn't a multiple of 4 the SD driver took a fresh internal DMA block per read (8 KB malloc,
// halved down to 512 bytes when internal RAM is in pieces). ~39 card commands and ~10 internal mallocs
// a frame. Here every read() starts on a sector and asks for whole sectors (the file's end aside):
// FatFs reads straight into the bounce buffer, one command per piece (~21 a frame), no driver mallocs.
// The few bytes past what was asked (< 512) wait in s_aw for the next call; a seek starts a sector
// early and skips the head. Window in PSRAM: no internal RAM.
#define AR_SECTOR 512
static EXT_RAM_BSS_ATTR uint8_t s_aw[AR_SECTOR];   // bytes [s_ar_file - s_ar_wlen, s_ar_file) of the file
static int s_ar_fd = -1;
static off_t s_ar_file;    // where the fd is (a sector boundary, the file's end aside)
static off_t s_ar_pos;     // the next byte handed out (s_ar_file - s_ar_wlen ... s_ar_file + 511)
static size_t s_ar_wlen;
static int64_t s_card_us;  // this frame's card time (read and unpack apart in the face window's lines)

static void aligned_seek(int fd, off_t off)
{
    s_ar_fd = fd;
    s_ar_wlen = 0;
    s_ar_pos = off;
    s_ar_file = lseek(fd, off & ~(off_t)(AR_SECTOR - 1), SEEK_SET);
    if (s_ar_file < 0) { s_ar_file = lseek(fd, off, SEEK_SET); s_ar_pos = s_ar_file; }   // (as before: an error shows at the read)
}

static uint8_t *bounce_ready(void)   // the same rules as read_all_inner: none while lean, only with the floor left over
{
    if (s_lean) return NULL;
    if (!bounce && calm_iram_take_ok(calm_call_live(live_mem_state())) && iram_room(heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                             BOUNCE_BYTES, IRAM_BOUNCE_FLOOR))
        bounce = heap_caps_malloc(BOUNCE_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    return bounce;
}

static size_t aligned_read_inner(int fd, uint8_t *dst, size_t n)
{
    if (fd != s_ar_fd) aligned_seek(fd, lseek(fd, 0, SEEK_CUR));   // (never expected: the loop seeks first)
    size_t got = 0;
    if (s_ar_pos < s_ar_file) {   // the last call's spare bytes
        size_t avail = (size_t)(s_ar_file - s_ar_pos), take = avail < n ? avail : n;
        memcpy(dst, s_aw + s_ar_wlen - avail, take);
        got += take;
        s_ar_pos += take;
    }
    if (got == n) return got;
    uint8_t *b = bounce_ready();
    if (!b) {   // no read buffer: straight in, from where the reader is
        if (s_ar_file != s_ar_pos) s_ar_file = lseek(fd, s_ar_pos, SEEK_SET);
        s_ar_wlen = 0;
        ssize_t k = s_ar_file == s_ar_pos ? read(fd, dst + got, n - got) : -1;
        if (k > 0) { got += k; s_ar_pos += k; s_ar_file = s_ar_pos; }
        return got;
    }
    while (got < n) {
        size_t skip = (size_t)(s_ar_pos - s_ar_file);   // a seek's head (under a sector)
        size_t need = skip + (n - got);
        size_t chunk = need >= BOUNCE_BYTES ? BOUNCE_BYTES : (need + AR_SECTOR - 1) & ~(size_t)(AR_SECTOR - 1);
        ssize_t k = read(fd, b, chunk);
        if (k <= 0) break;
        s_ar_file += k;
        s_ar_wlen = 0;
        if ((size_t)k <= skip) { s_ar_pos = s_ar_file; break; }   // the file ended inside the head
        size_t use = (size_t)k - skip < n - got ? (size_t)k - skip : n - got;
        memcpy(dst + got, b + skip, use);
        got += use;
        s_ar_pos += use;
        size_t rest = (size_t)k - skip - use;   // under a sector: only the last piece is rounded up
        if (rest) { memcpy(s_aw, b + skip + use, rest); s_ar_wlen = rest; }
        if ((size_t)k < chunk) break;   // the file's end
    }
    return got;
}

static TaskHandle_t s_player_th;
static size_t aligned_read(int fd, void *dst, size_t n)   // timed and counted like read_all_b
{
    int64_t t = esp_timer_get_time();
    s_rd_now++;
    size_t got = aligned_read_inner(fd, dst, n);
    s_rd_now--;
    int64_t us = esp_timer_get_time() - t;
    if (xTaskGetCurrentTaskHandle() == s_player_th) s_card_us += us;   // (the read-ahead's own reads: off the frame's path)
    s_rd_n++;
    s_rd_kb += got / 1024;
    if ((uint32_t)(us / 1000) > s_rd_max_ms) s_rd_max_ms = (uint32_t)(us / 1000);
    return got;
}

// Read-ahead (26 Dec, after the aligned reads: a face 14.7 s for a 13.5 s loop, card 45-85 ms and unpack
// 17-44 ms back to back). A reader task on core 0 reads the face file ahead into RA_BLOCKS PSRAM blocks (one
// piece from PSRAM's top since 27 Dec, see ra_make; separate blocks if none fits; not a frame buffer) while the
// player unpacks on core 1, so the card and the unpack overlap. At the file's end it goes on from the first
// frame, so a loop's restart finds frame 0
// already read. One writer (the reader: block contents, s_ra_tail) and one reader (the player: s_ra_head);
// the reader reads only under s_card_mu, which the player also takes to seek, stop, free or use the
// bounce buffer, so the player never closes a file under a read. It reads only while the player took a
// frame in the last RA_FRESH_MS and isn't paused for a recording: a hold, a call, a camera clip or a
// recording stops the player, and the reader stops with it (at most the ring's 128 KB after). Lent
// frames (SPR_LEND_*), a re-size and the Pals picker free the blocks.
#define RA_BLOCKS 6          // at most; 4 at least (RA_MIN), the last two only with PSRAM to spare
#define RA_MIN 4
#define RA_SPARE_KB 400      // blocks 5 and 6 only if PSRAM's largest piece stays this big after them (calls, Alerts)
static int s_ra_n = RA_MIN;   // blocks in the ring now
#define RA_BLOCK (32 * 1024)
#define RA_FRESH_MS 300
#define RA_COVER_HOLDS (~(7u | 32u | 64u | 512u | 2048u) & 0xFFFFu)   // holds that let the ring go (sprites_hold)
static uint8_t *s_ra[RA_BLOCKS];
static size_t s_ra_len[RA_BLOCKS];      // bytes in the block
static off_t s_ra_boff[RA_BLOCKS];      // the file offset of its first byte
static volatile uint32_t s_ra_head, s_ra_tail;   // blocks taken / blocks read (the ring holds tail - head)
static size_t s_ra_off;                 // the player's place in block head
static volatile bool s_ra_on, s_ra_err;
static int s_ra_fd = -1;
static off_t s_ra_loop;                 // where the file starts again after its end (the first frame)
static off_t s_ra_end;                  // where the frames end (a box table follows, 27 Dec); 0: the file's end
static volatile int64_t s_ra_used_at;   // the player's last take
static TaskHandle_t s_ra_task;
#define RA_FENCE() __atomic_thread_fence(__ATOMIC_SEQ_CST)

static int s_ra_empty;   // reads that brought nothing, in a row
static bool ra_fill_once(void)   // one block read ahead, if the ring has room and the player is playing
{
    bool did = false;
    card_lock();
    if (s_ra_on && !s_ra_err && s_ra_tail - s_ra_head < (uint32_t)s_ra_n && !s_paused && !s_close_req &&
        esp_timer_get_time() - s_ra_used_at < RA_FRESH_MS * 1000) {
        unsigned i = s_ra_tail % s_ra_n;
        if (s_ra_end && s_ar_pos >= s_ra_end) aligned_seek(s_ra_fd, s_ra_loop);   // the frames' end: never the box table
        off_t at = s_ar_pos;
        size_t want = s_ra_end && s_ra_end - at < RA_BLOCK ? (size_t)(s_ra_end - at) : RA_BLOCK;
        size_t n = aligned_read(s_ra_fd, s_ra[i], want);
        if (n < RA_BLOCK) aligned_seek(s_ra_fd, s_ra_loop);   // the file's end: on from the first frame
        if (n) {
            s_ra_len[i] = n;
            s_ra_boff[i] = at;
            RA_FENCE();
            s_ra_tail++;
            s_ra_empty = 0;
        } else if (++s_ra_empty > 2) s_ra_err = true;   // nothing at the start either: the player reads the error
        did = true;
    }
    card_unlock();
    return did;
}

static void ra_task(void *arg)
{
    for (;;) {
        if (ra_fill_once()) { if (s_player_th) xTaskNotifyGive(s_player_th); }
        else ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
    }
}

static void ra_stop(void)   // player task: no read under way after this, the ring empty
{
    card_lock();
    s_ra_on = false;
    s_ra_err = false;
    s_ra_empty = 0;
    s_ra_head = s_ra_tail = 0;
    s_ra_off = 0;
    s_ra_fd = -1;
    card_unlock();
}

static off_t ra_pos(void);
static volatile bool s_lend;   // (defined with the Pals picker's lend below)
static volatile bool s_ra_drop;   // a call short of room has the read-ahead's blocks (sprites_call_room)
// off the ring mid-loop: the aligned reader goes on from the player's place (an empty ring: the
// player took all the reader read, so the reader's own place, a loop's wrap included, is right)
static void ra_detach(int fd)
{
    if (!s_ra_on) return;
    off_t pos = ra_pos();
    ra_stop();
    card_lock();
    if (pos >= 0) aligned_seek(fd, pos);
    card_unlock();
}

static uint8_t *s_ra_one;   // the ring as one piece from PSRAM's top (s_ra[] point into it); NULL: separate blocks
static void ra_free(void)
{
    ra_stop();
    if (s_ra_one) { heap_caps_free(s_ra_one); s_ra_one = NULL; memset(s_ra, 0, sizeof(s_ra)); }
    for (int i = 0; i < RA_BLOCKS; i++) { heap_caps_free(s_ra[i]); s_ra[i] = NULL; }
}

// The ring as one piece from the top of PSRAM (psram_top_alloc; 27 Dec 3:34 PM: six callsim rounds with Pals and Music
// between them, largest 424 KB down to 228: freed for Pals, a call or the Z's, its separate blocks came back each time
// at the big block's bottom while small pieces took their old places, two more whenever PSRAM's free total allowed,
// and the big block lost a block at a time). Freed, it joins the big block again; taken again, it goes back to the
// top. Blocks 5 and 6 only if PSRAM's largest piece stays RA_SPARE_KB after them. Separate blocks if no piece fits.
static bool ra_make(void)   // the blocks, the lock and the reader, once; false: the face reads as before
{
    if (!s_card_mu) return false;
    if (!s_ra_task && xTaskCreatePinnedToCoreWithCaps(ra_task, "face_rd", 4096, NULL, 3, &s_ra_task, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_ra_task = NULL;   // (stack in PSRAM, as the player's: its card reads are the same)
        return false;
    }
    if (!s_ra[0]) {
        size_t lg = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
        int n = RA_MIN;
        while (n < RA_BLOCKS && lg >= (size_t)(n + 1) * RA_BLOCK + RA_SPARE_KB * 1024) n++;
        if ((s_ra_one = psram_top_alloc((size_t)n * RA_BLOCK))) {
            for (int i = 0; i < n; i++) s_ra[i] = s_ra_one + (size_t)i * RA_BLOCK;
            s_ra_n = n;
            return true;
        }
    }
    for (int i = 0; i < RA_MIN; i++)
        if (!s_ra[i] && !(s_ra[i] = heap_caps_malloc(RA_BLOCK, MALLOC_CAP_SPIRAM))) { ra_free(); return false; }
    s_ra_n = RA_MIN;   // (short of a piece for the ring: four blocks wherever they fit, as before; fewer, none)
    return true;
}

// the next byte the player takes, or -1 (nothing read yet)
static off_t ra_pos(void)
{
    if (s_ra_tail == s_ra_head) return -1;
    unsigned i = s_ra_head % s_ra_n;
    if (s_ra_off < s_ra_len[i]) return s_ra_boff[i] + (off_t)s_ra_off;
    if (s_ra_tail - s_ra_head < 2) return -1;
    return s_ra_boff[(i + 1) % s_ra_n];
}

// The file from off: the ring goes on where it is if it is already there (a loop's restart), else
// starts again. ahead false (a clip, a face from memory, no room): no reader, straight aligned reads.
static void src_seek(int fd, off_t off, off_t loop, bool ahead)
{
    if (ahead && s_ra_on && s_ra_fd == fd && ra_pos() == off) return;
    if (!s_card_mu) s_card_mu = xSemaphoreCreateMutex();   // (before the first lock: ~90 B internal, once)
    ra_stop();
    card_lock();
    aligned_seek(fd, off);
    if (ahead && !s_lend && !s_ra_drop && (s_ra[0] || ra_make())) {
        s_ra_fd = fd;
        s_ra_loop = loop;
        s_ra_used_at = esp_timer_get_time();
        s_ra_on = true;
    }
    card_unlock();
    if (s_ra_on && s_ra_task) xTaskNotifyGive(s_ra_task);
}

// the player's block with bytes left in it (a finished one goes back to the reader); NULL: the
// reader failed or nothing came for 3 s. Waiting counts as the frame's card time.
static const uint8_t *ra_block(size_t *left)
{
    int64_t t0 = esp_timer_get_time();
    for (;;) {
        s_ra_used_at = esp_timer_get_time();
        if (s_ra_tail != s_ra_head) {
            RA_FENCE();
            unsigned i = s_ra_head % s_ra_n;
            if (s_ra_off < s_ra_len[i]) {
                *left = s_ra_len[i] - s_ra_off;
                s_card_us += esp_timer_get_time() - t0;
                return s_ra[i] + s_ra_off;
            }
            RA_FENCE();
            s_ra_head++;   // done with it: the reader's again
            s_ra_off = 0;
            if (s_ra_task) xTaskNotifyGive(s_ra_task);
            continue;
        }
        if (s_ra_err || !s_ra_on || esp_timer_get_time() - t0 > 3000000) { s_card_us += esp_timer_get_time() - t0; return NULL; }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
    }
}

static size_t ra_read(void *dst, size_t n)
{
    size_t got = 0, left;
    const uint8_t *p;
    while (got < n && (p = ra_block(&left))) {
        size_t take = left < n - got ? left : n - got;
        memcpy((uint8_t *)dst + got, p, take);
        s_ra_off += take;
        got += take;
    }
    return got;
}

// n bytes in one piece, straight from the ring, or copied here when they cross a block's end (a row
// at most: 4 + 466 * 2). Good until the next call.
static EXT_RAM_BSS_ATTR uint8_t s_ra_row[1024];
static const uint8_t *ra_take(size_t n)
{
    size_t left;
    const uint8_t *p = ra_block(&left);
    if (!p || n > sizeof(s_ra_row)) return NULL;
    if (left >= n) { s_ra_off += n; return p; }
    return ra_read(s_ra_row, n) == n ? s_ra_row : NULL;
}

static unsigned ra_ahead_kb(void)   // read and not yet taken
{
    uint32_t h = s_ra_head, t = s_ra_tail;
    size_t b = 0;
    for (uint32_t k = h; k != t; k++) b += s_ra_len[k % s_ra_n];
    return (unsigned)((b > s_ra_off ? b - s_ra_off : 0) / 1024);
}

// a frame's bytes: from memory for a cached idle loop, else from the card
static size_t src_read(int fd, void *dst, size_t n)
{
    if (!s_from_mem) return s_ra_on ? ra_read(dst, n) : aligned_read(fd, dst, n);
    if (s_idle_pos >= s_idle_size) return 0;   // (a loop cut short on the card, or one that says it has more frames than it holds)
    if (n > s_idle_size - s_idle_pos) n = s_idle_size - s_idle_pos;
    memcpy(dst, s_idle_mem + s_idle_pos, n);
    s_idle_pos += n;
    return n;
}

// Version 2 frames are row-trimmed: per row, u16 first x and u16 count, then
// that many RGB565 pixels; everything else is black (pixels off). A frame is
// u32 byte count + rows. About 40% of a full frame, so it reads faster.
static uint16_t *s_span[2];   // per frame buffer, per row: [x0, x1) last drawn there
#define SPAN_BYTES (466 * 4)   // rows for any face, so a guest of another size fits (home_picker.c, 29 Dec)
static uint16_t s_fw, s_fh;    // the size of the frames in the two buffers now: home's (s_w, s_h), or the guest's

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

// The same rows, straight from the read-ahead's blocks: no copy into the stage first (a row that crosses
// a block's end is copied, ~4 a frame). len bytes exactly, as unpack_stream.
static bool unpack_ring(uint32_t len, int slot, uint16_t w, uint16_t h)
{
    uint8_t *dst = s_buf[slot];
    uint16_t *span = s_span[slot];
    if (!dst || !span) return false;
    for (uint16_t y = 0; y < h; y++) {
        const uint8_t *p = len >= 4 ? ra_take(4) : NULL;
        if (!p) return false;
        uint16_t x0 = p[0] | p[1] << 8, n = p[2] | p[3] << 8;
        len -= 4;
        if (x0 + n > w || (uint32_t)n * 2 > len) return false;
        if (n && !(p = ra_take((size_t)n * 2))) return false;
        len -= (uint32_t)n * 2;
        uint8_t *row = dst + (size_t)y * w * 2;
        uint16_t o0 = span[2 * y], o1 = span[2 * y + 1], x1 = x0 + n;
        if (n == 0) x0 = x1 = o0;
        if (o0 < x0) memset(row + o0 * 2, 0, ((o1 < x0 ? o1 : x0) - o0) * 2);
        if (o1 > x1) { uint16_t a = o0 > x1 ? o0 : x1; memset(row + a * 2, 0, (o1 - a) * 2); }
        if (n) memcpy(row + x0 * 2, p, n * 2);
        span[2 * y] = n ? x0 : 0;
        span[2 * y + 1] = n ? x1 : 0;
    }
    return len == 0;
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

// Version 3 from memory, as unpack_rows: the start frame Faces read while its face played (pick_step)
static bool unpack8_rows(const uint8_t *p, size_t len, int slot, uint16_t w, uint16_t h, const uint16_t *pal, uint16_t band_rows)
{
    uint8_t *dst = s_buf[slot];
    uint16_t *span = s_span[slot];
    const uint8_t *end = p + len;
    if (!dst || !span || !pal || !band_rows) return false;
    for (uint16_t y = 0; y < h; y++) {
        if (end - p < 4) return false;
        uint16_t x0 = p[0] | p[1] << 8, n = p[2] | p[3] << 8;
        p += 4;
        if (x0 + n > w || end - p < n) return false;
        uint8_t *row = dst + (size_t)y * w * 2;
        uint16_t o0 = span[2 * y], o1 = span[2 * y + 1], x1 = x0 + n;
        if (n == 0) x0 = x1 = o0;
        if (o0 < x0) memset(row + o0 * 2, 0, ((o1 < x0 ? o1 : x0) - o0) * 2);
        if (o1 > x1) { uint16_t a = o0 > x1 ? o0 : x1; memset(row + a * 2, 0, (o1 - a) * 2); }
        if (n) p8_row((uint16_t *)row + x0, p, n, pal + (size_t)(y / band_rows) * 256);
        span[2 * y] = n ? x0 : 0;
        span[2 * y + 1] = n ? x1 : 0;
        p += n;
    }
    return p == end;
}

// Version 3 (27 Dec, face_pal8.h): the same rows with a byte a pixel, looked up in the row's band palette.
// Half the card bytes of version 2 (Pip 164 -> ~83 KB a frame); the lookup is ~4-5 cycles a pixel, less
// than the card time it saves. Through the stage, as unpack_stream.
static bool unpack8_stream(stage_read_t rd, int fd, uint32_t len, int slot, uint16_t w, uint16_t h, const uint16_t *pal,
                           uint16_t band_rows)
{
    uint8_t *b = s_stage, *dst = s_buf[slot];
    uint16_t *span = s_span[slot];
    size_t have = 0, pos = 0;
    uint32_t left = len;
    if (!b || !dst || !span || !pal || !band_rows || (size_t)w + 4 > STAGE_BYTES) return false;
    for (uint16_t y = 0; y < h; y++) {
        for (int k = 0; k < 2; k++) {  // the row's 4-byte head, then its indexes: each whole in the stage
            size_t need = k == 0 ? 4 : (size_t)(b[pos + 2] | b[pos + 3] << 8) + 4;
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
        p8_row((uint16_t *)row + x0, p, n, pal + (size_t)(y / band_rows) * 256);
        span[2 * y] = n ? x0 : 0;
        span[2 * y + 1] = n ? x1 : 0;
        pos += 4 + (size_t)n;
    }
    return left == 0 && pos == have;
}

// Version 3 straight from the read-ahead's blocks, as unpack_ring
static bool unpack8_ring(uint32_t len, int slot, uint16_t w, uint16_t h, const uint16_t *pal, uint16_t band_rows)
{
    uint8_t *dst = s_buf[slot];
    uint16_t *span = s_span[slot];
    if (!dst || !span || !pal || !band_rows) return false;
    for (uint16_t y = 0; y < h; y++) {
        const uint8_t *p = len >= 4 ? ra_take(4) : NULL;
        if (!p) return false;
        uint16_t x0 = p[0] | p[1] << 8, n = p[2] | p[3] << 8;
        len -= 4;
        if (x0 + n > w || (uint32_t)n > len) return false;
        if (n && !(p = ra_take(n))) return false;
        len -= n;
        uint8_t *row = dst + (size_t)y * w * 2;
        uint16_t o0 = span[2 * y], o1 = span[2 * y + 1], x1 = x0 + n;
        if (n == 0) x0 = x1 = o0;
        if (o0 < x0) memset(row + o0 * 2, 0, ((o1 < x0 ? o1 : x0) - o0) * 2);
        if (o1 > x1) { uint16_t a = o0 > x1 ? o0 : x1; memset(row + a * 2, 0, (o1 - a) * 2); }
        if (n) p8_row((uint16_t *)row + x0, p, n, pal + (size_t)(y / band_rows) * 256);
        span[2 * y] = n ? x0 : 0;
        span[2 * y + 1] = n ? x1 : 0;
    }
    return len == 0;
}

// The playing file's palettes (version 3), read once when it opens. 6 bands (a 380 px face, 3 KB) or fewer go in
// internal RAM when PAL8_IRAM_FLOOR stays free after (the lookup is every pixel); more, or less room: PSRAM, where
// the data cache keeps the band in use. Freed with the frames for the camera player.
#define PAL8_IRAM_MAX   3072
#define PAL8_IRAM_FLOOR (32 * 1024)
static uint16_t *s_p8;        // per band 256 RGB565 colours (unused ones black)
static size_t s_p8_cap;       // bytes at s_p8
static bool s_p8_iram;
static uint16_t s_p8_rows;    // rows per band; 0: no palettes loaded (a version 3 frame won't unpack)
static off_t s_p8_len;        // the palette block's bytes: frame 0 starts at sizeof(h) + this (0 for versions 1 and 2)

static void pal8_free(void)
{
    heap_caps_free(s_p8);
    s_p8 = NULL;
    s_p8_cap = 0;
    s_p8_rows = 0;
}

// The file's palettes (dimmed for a dozing face: sleep playing idle). True for versions 1 and 2 (nothing to load).
static bool pal8_load(int fd, const sprite_hdr_t *h, bool dim)
{
    s_p8_len = 0;
    s_p8_rows = 0;
    if (h->version != 3) return true;
    uint16_t rows = 0;
    uint8_t bands = 0;
    if (lseek(fd, sizeof(*h), SEEK_SET) != (off_t)sizeof(*h) || !p8_head(fd, h->h, &rows, &bands)) return false;
    size_t bytes = P8_TABLE_BYTES(bands);
    if (!s_p8 || s_p8_cap != bytes) {
        pal8_free();
        bool in = bytes <= PAL8_IRAM_MAX && iram_room(heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                                                       heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), bytes, PAL8_IRAM_FLOOR);
        if (in) s_p8 = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        s_p8_iram = s_p8 != NULL;
        if (!s_p8) s_p8 = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
        if (!s_p8) return false;
        s_p8_cap = bytes;
        ESP_LOGI(TAG, "palettes: %u bands of %u rows, %u bytes in %s RAM (internal free %u KB)", (unsigned)bands, (unsigned)rows, (unsigned)bytes,
                 s_p8_iram ? "internal" : "PSRAM", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    }
    size_t got = p8_tables(fd, bands, s_p8);
    if (!got) return false;
    if (dim) p8_dim(s_p8, bytes / 2);   // sleep's 45%, once here rather than every pixel of every frame (dim_spans)
    s_p8_rows = rows;
    s_p8_len = 3 + (off_t)got;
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
// what bottom_clean changed in each buffer (27 Dec): a stored change box is of the frames as made, so the
// rows cleaned here in either frame are redrawn as well (show_slot, stored_box)
static EXT_RAM_BSS_ATTR face_box_t s_clean[2];
static void bottom_clean(int slot, uint16_t w, uint16_t h)
{
    uint16_t *span = s_span[slot];
    uint16_t *px = (uint16_t *)s_buf[slot];
    face_box_t *cl = &s_clean[slot & 1];
    *cl = (face_box_t){ 0, 0, 0, 0 };
    if (!span || !px || sprites_is_drawing(s_pal)) return;   // (a drawing's edge is the glass's)
    #define LIT(y) (span[2 * (y) + 1] > span[2 * (y)])
    #define CLEANED(y) face_box_join(cl, &(face_box_t){ (int16_t)span[2 * (y)], (int16_t)(y), (int16_t)span[2 * (y) + 1], (int16_t)((y) + 1) })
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
                CLEANED(y);
                memset(px + (size_t)y * w + span[2 * y], 0, (span[2 * y + 1] - span[2 * y]) * 2);
                span[2 * y] = span[2 * y + 1] = 0;
            }
            b = above;
        }
    }
    for (int i = 0; i < BOTTOM_FADE && b - i >= 0; i++) {   // i = 0 is the last row: darkest
        int y = b - i, k = (i + 1) * 256 / (BOTTOM_FADE + 1);
        if (!LIT(y)) continue;
        CLEANED(y);
        uint16_t *row = px + (size_t)y * w;
        for (int x = span[2 * y]; x < span[2 * y + 1]; x++) {
            uint16_t c = row[x];
            row[x] = (uint16_t)(((((c >> 11) * k) >> 8) << 11) | (((((c >> 5) & 63) * k) >> 8) << 5) | (((c & 31) * k) >> 8));
        }
    }
    #undef LIT
    #undef CLEANED
}

// A call short of room (27 Dec 2:10 PM: three calls from home with the face playing left PSRAM in pieces): the
// read-ahead's blocks (4-6 x 32 KB) go at the player's next pass and come back only after the call (off)
void sprites_call_room(bool on)
{
    s_ra_drop = on;
    sprites_poke();
}
bool sprites_ra_kept(void) { return s_ra[0] != NULL; }

static volatile int64_t s_hold_since;
static volatile int64_t g_sheet_since;   // SPRITES_HOLD_SHEET's last set
static volatile uint32_t s_home_frames;   // home face frames shown (sprites_home_frames)
uint32_t sprites_home_frames(void) { return s_home_frames; }
// the screenshot's hold (shot_hold_logic.h): its own clock (re-armed per strip), when it began, cut by the bound
static volatile int64_t g_snap_armed, g_snap_t0;
static volatile bool g_snap_cut;
static void shot_note(int64_t now, bool cut)   // once per shot: at its release, or when the bound cut it
{
    if (!g_snap_t0) return;
    use_log("screenshot: frame held %d ms%s", (int)((now - g_snap_t0) / 1000), cut ? " (cut at 3 s: the face moves again)" : "");
    g_snap_t0 = 0;
}
void sprites_hold(uint16_t bit, bool on)
{
    if (bit & SPRITES_HOLD_SHOT) {
        int64_t now = esp_timer_get_time();
        if (on) {
            if (!shot_hold_take(g_snap_cut)) bit &= ~SPRITES_HOLD_SHOT;   // cut by the bound: not again this shot
            else { if (!(s_hold & SPRITES_HOLD_SHOT)) g_snap_t0 = now; g_snap_armed = now; }
        } else {
            shot_note(now, false);
            g_snap_cut = false;
        }
        if (!bit) return;
    }
    if (bit & SPRITES_HOLD_SHEET) {   // its own clock: never restarts the slide holds' (sheet_hold_logic.h)
        if (on) { g_sheet_since = esp_timer_get_time(); s_hold |= SPRITES_HOLD_SHEET; }
        else s_hold &= ~SPRITES_HOLD_SHEET;
        bit &= ~SPRITES_HOLD_SHEET;
        if (!bit) return;
    }
    // every set restarts the clock: a drag re-sets its hold on each move, and
    // a slide hold set while a cover hold is already on must not count from
    // when the cover went on (it expired at once and the pal kept decoding
    // under every slide: 45-55 ms frames instead of ~12)
    if (on) { s_hold_since = esp_timer_get_time(); s_hold |= bit; }
    else s_hold &= ~bit;
}
// a screenshot is being taken: no face frame (home's or the Faces preview's) moves; player task
static bool shot_held(void)
{
    if (!(s_hold & SPRITES_HOLD_SHOT)) return false;
    int64_t now = esp_timer_get_time();
    if (shot_hold_on(true, g_snap_armed, now)) return true;
    s_hold &= ~SPRITES_HOLD_SHOT;   // never re-armed for 3 s: a stuck shot doesn't freeze the face
    g_snap_cut = true;
    shot_note(now, true);
    return false;
}
// A slide that gets cut short (a new touch deletes its animation) never runs
// its "done" callback, so a hold could stick and freeze the fox: holds expire.
static bool held(void)
{
    shot_held();   // (its own bound)
    // bits 1..4 are slide holds and expire; 8 and up (a full-screen app is
    // covering the pal) last until released
    if ((s_hold & 7) && esp_timer_get_time() - s_hold_since > 1500000) {
        ESP_LOGW(TAG, "hold %u expired", (unsigned)(s_hold & 7));
        s_hold &= ~7;
    }
    return s_hold != 0;
}
// Messages or the drawer moving or over home (SPRITES_HOLD_SHEET): in force within its bound; lapsed, the bit goes
// (the ordinary hold of the chat or the drawer still holds the face; only the one-off frames come through again)
static bool sheet_held(void)
{
    if (!(s_hold & SPRITES_HOLD_SHEET)) return false;
    if (sheet_hold_on(true, g_sheet_since, esp_timer_get_time())) return true;
    s_hold &= ~SPRITES_HOLD_SHEET;
    ESP_LOGW(TAG, "sheet hold lapsed (20 s since its last set)");
    return false;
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
// Per-pal nudges: none now (27 Dec: Moss's -10 px and Fox's 4 px / 26 px went with their faces, both hidden)
static int pal_dx(void) { return 0; }
static int s_push;   // px this pal sits lower so its head clears the alert badge by 5 px (measure_head, once per pal)
static int pal_dy_base(void) { return 0; }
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
static uint8_t *load_still_into(const char *path, int *w, int *h, bool player, uint8_t *into, size_t cap);
static volatile bool s_lend;   // the Pals picker has the stills' PSRAM (sprites_lend_stills)
// The camera player covers everything (sprites_release_frames): the frames, the stage and the
// quick-ask stills go back to PSRAM while it plays, rebuilt from the card when it closes
static volatile bool s_rel_req;    // asked for by the camera player
static volatile bool s_rel_gone;   // the player task has let them go
// A camera alert's still (27 Dec, sprites_lend_one): the face stops on the frame it shows and lends only the other
// frame block, so home keeps a still face until the player covers it (the whole release left it blank ~1 s)
static volatile bool s_one_req;    // asked for (cam_alert_make_room_still)
static volatile bool s_one_gone;   // the player task has lent it: s_buf[s_one_slot] is NULL
static volatile bool s_one_no;     // it couldn't (one shared buffer, a small face's plain block, the switcher on)
static volatile size_t s_one_need;
static int s_one_slot = -1;
static int64_t s_one_back_since;   // given back, its block not free yet: since when (one buffer for both past 2 s)
static bool s_one_back_said;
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
static char s_head_dir[64];   // whose head s_head_x/y are (load_talk_stills, or a pick's first frame)
// the picture where it belongs (display lock held): busts on the bottom edge, others in the middle,
// both s_push lower (no scaling: the pal just sits a few px lower, its body a little more past the glass)
static void pal_place(void)
{
    if (!s_img || !s_w) return;
    if (s_h == 380 || (s_w == 466 && s_h < 466)) lv_obj_align(s_img, LV_ALIGN_BOTTOM_MID, pal_dx(), pal_dy());   // a full-screen face kept as its lit rows sits on the bottom edge too
    else lv_obj_align(s_img, LV_ALIGN_CENTER, 0, s_push);
}
// the head in a frame's pixels: false if the frame is empty (the head stays unknown)
static bool head_from(const uint16_t *px, int w, int h)
{
    int top = -1, bottom = -1;
    for (int y = 0; y < h; y += 2)
        for (int x = 0; x < w; x += 2) {
            uint16_t c = px[y * w + x];
            if ((c >> 11) > 3 || ((c >> 5) & 63) > 7 || (c & 31) > 3) { if (top < 0) top = y; bottom = y; break; }
        }
    if (top < 0) return false;
    int band = top + (bottom - top) / 4, right = -1;   // the head: the top quarter of the body
    for (int y = top; y <= band; y += 2)
        for (int x = w - 1; x > right; x -= 2) {
            uint16_t c = px[y * w + x];
            if ((c >> 11) > 3 || ((c >> 5) & 63) > 7 || (c & 31) > 3) { right = x; break; }
        }
    s_head_x = right;
    s_head_y = top;
    return true;
}
static void head_push(void)
{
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
static void measure_head(void)
{
    char path[96];
    int w = 0, h = 0;
    snprintf(path, sizeof(path), "%s/idle.bin", s_dir);
    uint16_t *px = (uint16_t *)load_still_file(path, &w, &h, true);
    s_head_x = s_head_y = -1;
    if (!px) return;
    head_from(px, w, h);
    heap_caps_free(px);
    head_push();
}

#define STILLS_AFTER_PICK_US 4000000   // a picked face plays this long before its quick-ask stills are read
static void load_talk_stills(void)
{
    if (s_lend || s_rel_req || !strcmp(s_talk_still_dir, s_dir)) return;   // this pal's are loaded (or lent)
    // the head (its place under the badge) at once: it may move the picture. 27 Dec: not for a picked face, whose
    // middle frame from the card (~100-200 ms) held its first frame back: the player measures the frame it shows first
    if (strcmp(s_head_dir, s_dir) && !s_face_new) { strlcpy(s_head_dir, s_dir, sizeof(s_head_dir)); measure_head(); }
    // 27 Dec: the two stills are ~580 KB from the card (~200-300 ms): read right as Faces closed, they stopped a
    // picked face just as it began to move. A quick ask before then shows the frame it's on (talk_step: no still)
    if (s_face_new || esp_timer_get_time() - s_face_new_at < STILLS_AFTER_PICK_US) return;
    strlcpy(s_talk_still_dir, s_dir, sizeof(s_talk_still_dir));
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

// Stored change boxes (27 Dec): the face file's box table (sprites_to_sd.py), per frame what changed from
// the frame before, in PSRAM; NULL: a file without one, the frames are compared as before (changed_box).
// s_fr_tag: the file frame + 1 each buffer holds exactly as unpacked (0: anything else: a still, a fade, an
// overlay, a clip, the switcher's pal, another file); every other writer of the buffers clears it.
static face_box_t *s_boxes;
static EXT_RAM_BSS_ATTR int s_boxes_n;
static EXT_RAM_BSS_ATTR int s_fr_tag[2];
static void spans_full(int slot)   // the next unpack into this buffer clears whole rows
{
    s_fr_tag[slot & 1] = 0;
    for (int y = 0; s_span[slot] && y < s_fh; y++) { s_span[slot][2 * y] = 0; s_span[slot][2 * y + 1] = s_fw; }
}

// Redraw only what moved (16 Dec, speed): the pal's frames are full-screen pictures, and handing
// LVGL a new one redrew the whole screen every frame (home 14 fps while the pal moves, 32 still).
// The frame on screen is in the other buffer, so the rows that differ between the two give the box
// to redraw; outside a row's span both buffers are black, so comparing the spans' union is exact.
// The image keeps one descriptor (s_live) whose pixels are swapped in place: lv_image_set_src
// always redraws all of it. Anything unusual (scaled, another picture shown, first frame) redraws all.
static lv_image_dsc_t s_live;
static int s_live_slot = -1;
static volatile int64_t s_frame_ms;      // the last face frame shown (ms since boot)
static volatile bool s_wd_kick;          // the face watch asks for room and a reload
static volatile bool s_wd_take;          // ...and the face's own frame pair back (nothing lends it: face_wd_tick)
static volatile bool s_wd_nofile, s_wd_readfail;   // the player's last try: no file / a frame wouldn't read

static bool changed_box(int slot, lv_area_t *box)   // false: nothing changed
{
    const uint16_t *nw = (const uint16_t *)s_buf[slot], *od = (const uint16_t *)s_buf[slot ^ 1];
    const uint16_t *sn = s_span[slot], *so = s_span[slot ^ 1];
    int x0 = s_fw, x1 = 0, y0 = s_fh, y1 = -1;
    for (int y = 0; y < s_fh; y++) {
        int a0 = sn[2 * y], a1 = sn[2 * y + 1], b0 = so[2 * y], b1 = so[2 * y + 1];
        if (a1 <= a0 && b1 <= b0) continue;   // black in both
        int u0 = a1 <= a0 ? b0 : b1 <= b0 ? a0 : (a0 < b0 ? a0 : b0);
        int u1 = a1 <= a0 ? b1 : b1 <= b0 ? a1 : (a1 > b1 ? a1 : b1);
        size_t r = (size_t)y * s_fw;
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

// The file's box for this frame when the buffer on screen holds the frame before it, joined with what
// bottom_clean changed in both: 1 a box, 0 nothing changed, -1 not usable (compare the frames instead)
static int stored_box(int slot, lv_area_t *box)
{
    int fr = s_fr_tag[slot] - 1, other = s_fr_tag[slot ^ 1] - 1;
    if (!s_boxes || s_buf[0] == s_buf[1] || !face_box_usable(s_boxes_n, fr, other)) return -1;
    face_box_t b = s_boxes[fr];
    face_box_join(&b, &s_clean[slot]);
    face_box_join(&b, &s_clean[slot ^ 1]);
    if (face_box_empty(&b)) return 0;
    *box = (lv_area_t){ b.x0, b.y0, b.x1 - 1, b.y1 - 1 };
    return 1;
}

// Face refreshes timed in the LVGL task (27 Dec): the refresh that starts while a face frame waits is that
// frame's. draw: its time less the time in flushes and waits for the glass; glass: its first strip handed to
// the panel to its last strip sent (flushwatch_mark). Read and reset under the display lock (the player).
static EXT_RAM_BSS_ATTR face_tstat_t s_ft[FT_N];   // read, unpack, box: the player; draw, glass: the LVGL task
static EXT_RAM_BSS_ATTR int s_ft_late, s_ft_gap_ms;  // this loop's frames 1.3x late, and its longest gap (ms)
static volatile bool s_face_inv;   // show_slot invalidated a face frame: the next refresh draws it
static bool s_face_refr;           // the refresh under way is a face frame's
bool sprites_face_refresh(void) { return s_face_refr; }
// the Pals sheet's preview the same (27 Dec): guest_show invalidated a frame, the refresh under way draws it
static volatile bool s_guest_inv;
static bool s_guest_refr;
bool sprites_guest_refresh(void) { return s_guest_refr; }
bool sprites_face_frame_waiting(void) { return s_face_inv || s_face_refr; }   // (either side of face_refr_cb's REFR_START)
static EXT_RAM_BSS_ATTR int64_t s_refr_t0, s_refr_out0, s_refr_out, s_refr_flush0, s_glass_from;
static void face_refr_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    switch (lv_event_get_code(e)) {
    case LV_EVENT_REFR_START:
        if (s_glass_from && flushwatch_mark_done() > s_glass_from) {   // the last face frame's, now sent
            face_tstat_add(&s_ft[FT_GLASS], flushwatch_mark_done() - s_glass_from);
            s_glass_from = 0;
        }
        s_face_refr = s_face_inv;
        s_face_inv = false;
        s_guest_refr = s_guest_inv;
        s_guest_inv = false;
        s_refr_t0 = now;
        s_refr_out = s_refr_flush0 = 0;
        break;
    case LV_EVENT_FLUSH_START:
        if (s_face_refr && !s_refr_flush0) s_refr_flush0 = now;
        s_refr_out0 = now;
        break;
    case LV_EVENT_FLUSH_WAIT_START:
        s_refr_out0 = now;
        break;
    case LV_EVENT_FLUSH_FINISH:
    case LV_EVENT_FLUSH_WAIT_FINISH:
        if (s_refr_out0) s_refr_out += now - s_refr_out0;
        s_refr_out0 = 0;
        break;
    case LV_EVENT_RENDER_START:   // (after LVGL joined them) a face frame's areas drawn top to bottom, as the TE
        if (s_face_refr) {        // hold reckons: the waveform's band, asked for last, is sent before the rows below it
            lv_display_t *d = lv_event_get_target(e);
            for (uint32_t i = 1; i < d->inv_p; i++)
                for (uint32_t j = i; j > 0 && d->inv_areas[j - 1].y1 > d->inv_areas[j].y1; j--) {
                    lv_area_t a = d->inv_areas[j]; d->inv_areas[j] = d->inv_areas[j - 1]; d->inv_areas[j - 1] = a;
                    uint8_t f = d->inv_area_joined[j]; d->inv_area_joined[j] = d->inv_area_joined[j - 1]; d->inv_area_joined[j - 1] = f;
                }
        }
        break;
    case LV_EVENT_REFR_READY:
        s_guest_refr = false;
        if (!s_face_refr) break;
        s_face_refr = false;
        face_tstat_add(&s_ft[FT_DRAW], now - s_refr_t0 - s_refr_out - board_te_refr_hold_us());   // (a TE hold isn't drawing)
        if (s_refr_flush0) { s_glass_from = s_refr_flush0; flushwatch_mark(); }
        break;
    default:
        break;
    }
}

// A face frame's box, less the talking bar's middle when it's up over the face (27 Dec, "talkbar 1": every face frame
// redrew the whole bar, the TE wait too slow on 100% of them): its glass there hides the face whole and changes only
// at its own refresh (ui_frost.c). Up to four pieces around it.
static void face_inv(const lv_area_t *box)
{
    lv_area_t hole, in;
    if (!ui_frost_face_hole(&hole) || !lv_area_intersect(&in, box, &hole)) { lv_obj_invalidate_area(s_img, box); return; }
    lv_area_t p[4] = { { box->x1, box->y1, box->x2, in.y1 - 1 }, { box->x1, in.y1, in.x1 - 1, in.y2 },
                       { in.x2 + 1, in.y1, box->x2, in.y2 }, { box->x1, in.y2 + 1, box->x2, box->y2 } };
    for (int i = 0; i < 4; i++)
        if (p[i].x1 <= p[i].x2 && p[i].y1 <= p[i].y2) lv_obj_invalidate_area(s_img, &p[i]);
}

static void refr_cb_once(void)   // face_refr_cb on the display, once (the home face's or the Pals preview's first frame)
{
    static bool timed;
    if (!timed && lv_display_get_default()) { lv_display_add_event_cb(lv_display_get_default(), face_refr_cb, LV_EVENT_ALL, NULL); timed = true; }   // (void in LVGL 9.4)
}
static void show_slot(int slot, bool all)   // all: a new face's first frame (every picture swapped, seen or not)
{
    refr_cb_once();
    lv_area_t a, box;
    lv_obj_get_coords(s_img, &a);
    bool part = s_live_slot == (slot ^ 1) && lv_image_get_src(s_img) == &s_live && s_span[0] && s_span[1] &&
                s_live.header.w == s_w && s_live.header.h == s_h && lv_area_get_width(&a) == s_w &&
                lv_area_get_height(&a) == s_h && lv_image_get_scale_x(s_img) == LV_SCALE_NONE &&
                lv_image_get_scale_y(s_img) == LV_SCALE_NONE && lv_image_get_rotation(s_img) == 0 && !all;
    s_live = s_dsc[slot];   // the same descriptor, this buffer's pixels
    s_live_slot = slot;
    s_frame_ms = esp_timer_get_time() / 1000;   // (the face watchdog)
    if (part) {
        int64_t b0 = esp_timer_get_time();
        int got = stored_box(slot, &box);   // the file's box (27 Dec), else the frames compared
        if (got < 0) got = changed_box(slot, &box);
        face_tstat_add(&s_ft[FT_BOX], esp_timer_get_time() - b0);
        if (got) {
            lv_area_move(&box, a.x1, a.y1);
            face_inv(&box);
            s_face_inv = true;
        }
    } else {
        lv_image_set_src(s_img, &s_live);
        lv_obj_invalidate(s_img);
        s_face_inv = true;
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
// Its frames as home's (27 Dec: no tearing in the switcher): one descriptor whose pixels are swapped in place
// (lv_image_set_src redrew the whole 270 px square every frame), only the changed box redrawn (the file's stored box,
// else the frames compared), scaled onto the glass, and the refresh flagged for the TE hold (board.c, kind TE_K_PALS).
// Display lock held.
static EXT_RAM_BSS_ATTR lv_image_dsc_t s_gdsc;
// the picker on home (home_picker.c, 29 Dec): it draws the frames itself, so it takes a face of any size, is told which
// part changed (NULL: all of it), and may freeze the guest on the frame it shows
static void (*s_guest_box)(const face_box_t *);
static volatile bool s_guest_still;
static bool s_guest_any;            // the guest's frames may be another size than home's (it said so)
static volatile bool g_own_back;    // home's own frame isn't back in the buffers yet
static volatile int s_guest_ran;    // the last ask the player has acted on
static lv_image_dsc_t guest_dsc(int slot)
{
    lv_image_dsc_t d = s_dsc[slot];
    d.header.w = s_fw;
    d.header.h = s_fh;
    d.header.stride = s_fw * 2;
    d.data_size = (uint32_t)s_fw * s_fh * 2;
    return d;
}
static void guest_show(int slot, bool first)
{
    refr_cb_once();
    s_gdsc = guest_dsc(slot);
    lv_image_cache_drop(&s_gdsc);   // (the same descriptor, new pixels: never a kept copy of the last)
    if (first || lv_image_get_src(s_guest_img) != &s_gdsc || !s_span[0] || !s_span[1] || s_buf[0] == s_buf[1]) {
        lv_image_set_src(s_guest_img, &s_gdsc);
        if (s_guest_box) s_guest_box(NULL);
        s_guest_inv = true;
        return;
    }
    lv_area_t box;
    int got = stored_box(slot, &box);
    if (got < 0) got = changed_box(slot, &box);
    if (!got) return;   // nothing moved: nothing sent
    lv_area_t c, a;
    lv_obj_get_coords(s_guest_img, &c);
    face_box_t b = { (int16_t)box.x1, (int16_t)box.y1, (int16_t)(box.x2 + 1), (int16_t)(box.y2 + 1) };
    if (s_guest_box) { s_guest_box(&b); s_guest_inv = true; return; }
    int x1, y1, x2, y2;
    face_box_scaled(&b, c.x1, c.y1, lv_image_get_scale(s_guest_img), 2, &x1, &y1, &x2, &y2);
    a = (lv_area_t){ x1, y1, x2, y2 };
    lv_obj_t *clip = lv_obj_get_parent(s_guest_img);   // the 270 px square it is cropped to
    lv_obj_invalidate_area(clip ? clip : s_guest_img, &a);
    s_guest_inv = true;
}
static void (*s_guest_first)(const lv_image_dsc_t *);
void sprites_guest(const char *pal, lv_obj_t *img, void (*first)(const lv_image_dsc_t *d))
{
    strlcpy(s_guest_pal, pal && img ? pal : "", sizeof(s_guest_pal));
    s_guest_img = pal ? img : NULL;
    s_guest_first = first;
    s_guest_box = NULL;
    s_guest_any = false;
    s_guest_still = false;
    s_guest_gen++;
}
void sprites_guest_drawn(const char *pal, lv_obj_t *img, void (*box)(const face_box_t *b))
{
    sprites_guest(pal, img, NULL);   // (under the display lock, as the caller holds it: the player reads all of it there)
    s_guest_box = pal ? box : NULL;
    s_guest_any = pal != NULL;
}
void sprites_guest_freeze(bool on) { s_guest_still = on; }   // display lock: no frame lands after this
bool sprites_guest_over(void) { return !s_guest_img && s_guest_ran == s_guest_gen && !g_own_back && !s_face_new; }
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
static bool s_rel_failed;   // its pair wasn't whole at the first try (one line, not one every try)
static bool s_rel_said;     // no room said, once per return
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
    ra_free();   // the read-ahead's 128 KB too (stopped before the file closed)
    pal8_free();   // a version 3 face's palettes (up to 3 KB internal): loaded again when the file opens
    card_lock();
    heap_caps_free(bounce);   // the card-read buffer too: 8 KB of internal RAM the player's decoding may need
    bounce = NULL;
    card_unlock();
    s_rel_failed = false;
    ESP_LOGI(TAG, "camera player: frames let go; PSRAM free %u KB (largest %u KB)",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}
// The face's return under a call (calm_call_logic.h): held while a call is live and Messages or the drawer covers home
// whole, or while the Tell Puffs fold moves and settles; home in sight again (the sheet on its way down), the call over
// or the fold settled, and it comes back at once. Player task
static bool s_back_held_said;
static bool face_back_held(void)
{
    bool held = calm_face_back_held(calm_call_live(live_state()), true, nav_sheet_covers_home(), nav_fold_settling());
    if (held != s_back_held_said) {
        s_back_held_said = held;
        use_log(held ? "pal: return held (a call under Messages, or the Tell Puffs fold)" : "pal: return goes on (home in sight, the call over or the fold settled)");
    }
    return held;
}
// ...and until nothing has moved for a while (calm_back_waits, 29 Dec): a slide, a scroll, a sheet, a talk connecting. Another
// screen opening counts as a movement, so the wait starts over. Player task
static int64_t s_back_ms, s_back_moved_ms;   // given back; last seen moving since
static bool s_back_still;                    // back with its one picture, which it stays on
#define HOLDS_MOVING  7u   // nav.c's HOLD_DRAG, HOLD_SHEET, HOLD_PANEL: a finger or a spring has something
#define HOLD_APP_OVER 8u   // ...and its HOLD_COVER
static bool face_back_waits(void)
{
    int64_t now = esp_timer_get_time() / 1000;
    if (ui_meas_busy() || nav_sheet_busy() || (s_hold & HOLDS_MOVING) || calm_connecting(live_state())) s_back_moved_ms = now;
    return calm_back_waits(s_back_ms, s_back_moved_ms, now);
}
// How long each part of the handover took (29 Dec), one line each way
static struct { int64_t t0, blocks, opened; int wait, lock, tries; } s_ho;
static int64_t s_rel_fail_since;
static int64_t s_compact_at;
// No room for the face's frames on the way back (27 Dec 2:15 PM: home with no face after a call): what else can go,
// goes, before each try (at most every 3 s): the read-ahead's blocks, the pool's spare frame blocks, the last-resort
// block and Alerts' made-ahead picture. The tries go on (every 250 ms) till the face is back
// 27 Dec, 14:42: Music closed with PSRAM at 30 KB and home stayed blank: also the talking bar's glass copy and the
// call's kept buffers (~176 KB), and at most every FACE_COMPACT_MS (the tries themselves every FACE_RETRY_MS)
static void frames_compact(void)
{
    int64_t now = esp_timer_get_time();
    if (s_compact_at && now - s_compact_at < FACE_COMPACT_MS * 1000LL) return;
    s_compact_at = now;
    size_t l0 = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    ra_free();
    bigbuf_trim_all();
    mem_rescue_give();
    watch_warm_free();
    live_keep_free();
    if (bsp_display_lock(100) == ESP_OK) {
        ui_frost_drop_copies();
        bsp_display_unlock();
    }
    use_log("pal: making room to come back, PSRAM largest %u -> %u KB", (unsigned)(l0 / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}
static bool frames_rebuild(void)
{
    bool was_out = !s_buf[0] || !s_buf[1];
    // its own pair (arena, 27 Dec): only those for 2 s (a borrower giving one back), then the pool too
    bool pool_ok = s_rel_failed && esp_timer_get_time() - s_rel_fail_since > 2000000;
    // room is made only once the pool may serve it: until then only the pair will do, and no freed room brings it sooner
    // (28 Dec 8:44: a clip closed mid-frame; Alerts' picture and the read-ahead went for nothing)
    if (was_out && pool_ok) frames_compact();
    for (int i = 0; i < 2; i++)
        if (!s_buf[i]) s_buf[i] = bigbuf_face_get((size_t)s_w * s_h * 2, true, pool_ok);   // the clip's blocks, as they are
    // 23 Dec 7:01 PM ("background missing"): PSRAM in pieces (largest 296 KB) after the camera player, so the
    // second 434 KB frame never came and home stayed without its face. Past 2 s, one buffer serves both: a frame
    // may tear while it decodes, but the face is there
    if (s_buf[0] && !s_buf[1] && s_rel_failed && esp_timer_get_time() - s_rel_fail_since > 2000000) {
        s_buf[1] = s_buf[0];
        use_log("pal: back with one frame buffer (PSRAM largest %u KB)", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    }
    if (!s_buf[0] || !s_buf[1]) {
        unsigned blk = (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024);
        if (!s_rel_failed) {
            s_rel_fail_since = esp_timer_get_time();
            s_rel_said = false;
            use_log("pal: a frame block of its own is still out (a clip's last frame): back as soon as it is");
        } else if (pool_ok && !s_rel_said) {   // past 2 s, and the pool had none either: really no room
            s_rel_said = true;
            perf_note("{\"k\":\"playermode_rebuild_fail\",\"psram_free_kb\":%u,\"psram_largest_kb\":%u}",
                      (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), blk);
            use_log("pal: no room to come back yet (PSRAM largest %u KB)", blk);
        }
        s_rel_failed = true;
        return false;
    }
    int64_t l0 = esp_timer_get_time();
    bsp_display_lock(-1);
    s_ho.lock = (int)((esp_timer_get_time() - l0) / 1000);
    for (int i = 0; i < 2; i++) s_dsc[i].data = s_buf[i];
    bsp_display_unlock();
    if (was_out) { mem_note("face frames back"); mem_map("face frames back"); }
    return true;
}
// (s_player_th: declared with the card readers above)
void sprites_poke(void) { if (s_player_th) xTaskNotifyGive(s_player_th); }

// The file's box table (27 Dec, sprites_to_sd.py): after the frames, 8 bytes a frame, then "PBOX", u16 frames,
// u16 0. Read once when the file opens, into PSRAM (~1 KB). Returns where the frames end (the read-ahead
// stops there), 0 for a file without one: its frames are compared as before.
static off_t boxes_load(int fd, const sprite_hdr_t *h)
{
    heap_caps_free(s_boxes);
    s_boxes = NULL;
    s_boxes_n = 0;
    s_fr_tag[0] = s_fr_tag[1] = 0;
    size_t tb = (size_t)h->frames * sizeof(face_box_t);
    off_t size = lseek(fd, 0, SEEK_END);
    uint8_t tail[8];
    if (size < (off_t)(sizeof(*h) + tb + 8) || lseek(fd, size - 8, SEEK_SET) < 0 || read(fd, tail, 8) != 8 ||
        memcmp(tail, "PBOX", 4) || (tail[4] | tail[5] << 8) != h->frames)
        return 0;
    face_box_t *b = heap_caps_malloc(tb, MALLOC_CAP_SPIRAM);
    if (!b) return 0;
    if (lseek(fd, size - 8 - (off_t)tb, SEEK_SET) < 0 || read(fd, b, tb) != (ssize_t)tb || !face_boxes_ok(b, h->frames, h->w, h->h)) {
        heap_caps_free(b);
        return 0;
    }
    s_boxes = b;
    s_boxes_n = h->frames;
    return size - 8 - (off_t)tb;
}

// 27 Dec: where frame n starts, for a picked face's start=N (a v2 file's frames are u32-length-prefixed: n 4-byte
// reads, pread so the file's place doesn't move, a ms or so each; from memory when the idle loop is kept there).
// Version 3's frames are the same, after its palettes (pal8_load: s_p8_len).
static off_t frame_at(int fd, const sprite_hdr_t *h, int n, size_t frame_bytes)
{
    off_t o = sizeof(*h) + s_p8_len;
    if (h->version == 1) return o + (off_t)n * (off_t)frame_bytes;
    card_lock();
    for (int i = 0; o >= 0 && i < n; i++) {
        uint32_t len = 0;
        if (s_from_mem) { if ((size_t)o + 4 <= s_idle_size) memcpy(&len, s_idle_mem + o, 4); else o = -1; }
        else if (pread(fd, &len, 4, o) != 4) o = -1;
        if (o >= 0) o = len <= (size_t)h->w * h->h * 2 + h->h * 4 ? o + 4 + (off_t)len : -1;
    }
    card_unlock();
    return o;
}

// ---- Faces' pick, ready before the tap (27 Dec: finn 868 ms, ollie 840, juniper 831 from the pick to the first
// frame). While a face plays in Faces, its start frame (the profile's start=N) is read into PSRAM a piece per preview
// frame, so the preview never stops for it; a pick of that face then shows it from memory at once and streams on from
// the frame after (no profile read, no length walk, no first read from the card). One face at a time, at most
// PICK_MAX, only with PICK_FLOOR of PSRAM left after it; freed when another face plays, PICK_KEEP_US after the preview
// stops without a pick, or once shown. Player task only.
#define PICK_MAX     (192 * 1024)   // the start frame's packed rows (a v2 380 px frame ~164 KB, v3 ~83 KB)
#define PICK_FLOOR   (256 * 1024)   // PSRAM left free after it (the picker's next pictures, ~190 KB a face)
#define PICK_PIECE   (32 * 1024)    // read per preview frame (~12 ms of card)
#define PICK_KEEP_US 2000000        // the pick's tick shows 300 ms before home: kept this long after the preview stops
typedef struct {
    char pal[24];
    uint8_t *buf;           // the start frame's rows (after its u32 length)
    uint32_t len, got;      // its bytes / read so far
    off_t at;               // where those rows are in the file
    int start;              // its frame number
    uint16_t frames, version, w, h;
    int64_t stopped_us;     // the preview stopped (0: playing)
    bool done;              // ready, or nothing to keep for this face (too big, no room, unreadable): not tried again
} pick_pre_t;
static EXT_RAM_BSS_ATTR pick_pre_t s_pick;
static void pick_free(void)
{
    heap_caps_free(s_pick.buf);
    memset(&s_pick, 0, sizeof(s_pick));
}
static bool pick_ready(const char *pal, const sprite_hdr_t *h)
{
    return s_pick.buf && s_pick.done && s_pick.got == s_pick.len && !strcmp(s_pick.pal, pal) && s_pick.frames == h->frames &&
           s_pick.version == h->version && s_pick.w == h->w && s_pick.h == h->h;
}
// one step after each preview frame of pal (gfd: its file, its palettes loaded); shown: preview frames so far
static void pick_step(int gfd, const char *pal, const sprite_hdr_t *gh, int shown)
{
    if (strcmp(s_pick.pal, pal)) { pick_free(); strlcpy(s_pick.pal, pal, sizeof(s_pick.pal)); }
    s_pick.stopped_us = 0;
    if (s_pick.done || shown < 2 || !strcmp(pal, s_pal)) return;   // (the current face: a tap just goes home)
    if (!s_pick.buf) {
        s_pick.done = true;   // until it's under way
        if (gh->version != 2 && gh->version != 3) return;
        int start = voicechat_face_start(pal, gh->frames);
        off_t o = frame_at(gfd, gh, start, 0);   // (a couple of 4-byte reads: start=N is a few frames in)
        uint32_t len = 0;
        card_lock();
        bool ok = o > 0 && pread(gfd, &len, 4, o) == 4;
        card_unlock();
        size_t free_b = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        if (!ok || !len || len > PICK_MAX || len > (size_t)gh->w * gh->h * 2 + gh->h * 4 || free_b < len + PICK_FLOOR ||
            heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < len) {
            use_log("pick: %s frame %d not kept for a pick (%u KB, PSRAM free %u KB)", pal, start, (unsigned)(len / 1024), (unsigned)(free_b / 1024));
            return;
        }
        if (!(s_pick.buf = heap_caps_malloc(len, MALLOC_CAP_SPIRAM))) return;
        s_pick.len = len;
        s_pick.got = 0;
        s_pick.at = o + 4;
        s_pick.start = start;
        s_pick.frames = gh->frames;
        s_pick.version = gh->version;
        s_pick.w = gh->w;
        s_pick.h = gh->h;
        s_pick.done = false;
        return;   // the first piece after the next preview frame
    }
    size_t n = s_pick.len - s_pick.got < PICK_PIECE ? s_pick.len - s_pick.got : PICK_PIECE;
    off_t back = lseek(gfd, 0, SEEK_CUR);   // the preview's place: put back after the piece
    bool ok = back >= 0 && lseek(gfd, s_pick.at + s_pick.got, SEEK_SET) == s_pick.at + (off_t)s_pick.got &&
              read_all(gfd, s_pick.buf + s_pick.got, n) == n;
    if (back >= 0) lseek(gfd, back, SEEK_SET);
    if (!ok) {
        ESP_LOGW(TAG, "pick: %s frame %d unreadable", pal, s_pick.start);
        heap_caps_free(s_pick.buf);
        s_pick.buf = NULL;
        s_pick.done = true;
        return;
    }
    s_pick.got += n;
    if (s_pick.got == s_pick.len) {
        s_pick.done = true;
        ESP_LOGI(TAG, "pick: %s frame %d ready (%u KB, PSRAM free %u KB)", pal, s_pick.start, (unsigned)(s_pick.len / 1024),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    }
}

// The art's box of the face playing in Faces, from its middle frame as the preview unpacks it (27 Dec): the same
// rows sprites_measure reads from the card (~100-200 ms on the LVGL task, holding the glass) when a pick is placed.
// Written by the player under the display lock; sprites_measure (the LVGL task, under it) takes it for that face.
static EXT_RAM_BSS_ATTR struct { char pal[24]; int w, h, box[4]; } s_meas_kept;
static EXT_RAM_BSS_ATTR int64_t s_guest_off_us;   // Faces' preview stopped (0: playing): the kept box goes 10 s later
static void meas_keep(const char *pal, int slot, uint16_t w, uint16_t h)
{
    const uint16_t *px = (const uint16_t *)s_buf[slot], *span = s_span[slot];
    if (!px || !span) return;
    int x0 = w, x1 = -1, y0 = h, y1 = -1;
    for (int y = 0; y < h; y += 2) {   // every other row, as sprites_measure
        int rx = span[2 * y], n = span[2 * y + 1] - rx;
        if (n <= 0) continue;
        int a = x0, b = x1;
        vc_box_row(px + (size_t)y * w + rx, rx, n, &a, &b);
        if (b >= 0) {
            x0 = a; x1 = b;
            if (y < y0) y0 = y;
            y1 = y;
        }
    }
    bsp_display_lock(-1);
    s_meas_kept.pal[0] = 0;
    if (x1 >= 0) {
        s_meas_kept.w = w;
        s_meas_kept.h = h;
        s_meas_kept.box[0] = x0; s_meas_kept.box[1] = y0; s_meas_kept.box[2] = x1; s_meas_kept.box[3] = y1;
        strlcpy(s_meas_kept.pal, pal, sizeof(s_meas_kept.pal));
    }
    bsp_display_unlock();
}

// a guest of another size: both of the face's blocks hold a frame of it (its own pair holds any face's)
static bool guest_fits(const sprite_hdr_t *g)
{
    size_t n = (size_t)g->w * g->h * 2;
    return s_buf[0] && s_buf[1] && s_buf[0] != s_buf[1] && g->w <= 466 && g->h <= 466 && bigbuf_cap(s_buf[0]) >= n && bigbuf_cap(s_buf[1]) >= n;
}

// Which states play the same clip on this face (29 Dec 6:04 PM: picked up, it played 2.6 s of its "wake" row, faded, and began
// again: one-loop faces have no such row, or a copy, so idle's own loop was opened twice). Looked at once a face, at its first
// change of state, never at a pick
static char s_clips_dir[64];
static int8_t s_clip[SPR_COUNT];
static void clips_look(void)
{
    if (!strcmp(s_clips_dir, s_dir)) return;
    static EXT_RAM_BSS_ATTR face_clip_id_t id[SPR_COUNT];
    char dir[64];
    strlcpy(dir, s_dir, sizeof(dir));
    for (int i = 0; i < SPR_COUNT; i++) {
        memset(&id[i], 0, sizeof(id[i]));
        sprite_hdr_t hh;
        FILE *f = open_state((sprite_state_t)i, &hh);
        if (!f) continue;                 // missing: idle's (as the player opens it)
        struct stat sb;
        rewind(f);
        id[i].n = (uint16_t)fread(id[i].head, 1, sizeof(id[i].head), f);
        id[i].size = !fstat(fileno(f), &sb) ? (uint32_t)sb.st_size : 0;
        fclose(f);
    }
    int own = face_clips(id, SPR_COUNT, SPR_IDLE, s_clip);
    if (strcmp(dir, s_dir)) return;       // another face was picked meanwhile
    strlcpy(s_clips_dir, dir, sizeof(s_clips_dir));
    use_log("pal: %d clip%s for its %d states", own, own == 1 ? "" : "s", SPR_COUNT);
}

static void player_task(void *arg)
{
    s_player_th = xTaskGetCurrentTaskHandle();
    bigbuf_fixed_on_back(sprites_poke);   // a frame block given back late (a clip closed mid-frame): awake at once
    sprite_state_t cur = SPR_COUNT;
    bool cur_low = false;
    bool sleep_dim = false;   // sleep plays the idle loop (a one-loop face): dimmed here, as the converter's copy was
    sprite_hdr_t h = {0};
    FILE *f = NULL;
    vplay_t *vid = NULL;
    uint16_t *fade_from = NULL;   // last picture of the previous state, blended out over ~0.3 s
    int fade_left = 0;   // this row as video (CONFIG_PUFFS_VIDEO_PALS), when the pal has a clip
    int frame = 0, slot = 0;
    int start_at = 0;            // 27 Dec: a picked face's first frame (its profile's start=N), used at the next frame 0
    bool face_pending = false;   // the face opened is a newly chosen one (s_face_new)
    bool pick_use = false;       // 27 Dec: its start frame is in memory from Faces (s_pick): shown from there
    bool pick_shown = false;     // ... and it was (the first-frame line says so)
    FILE *pre_f = NULL;          // the new face's file, opened before a re-size frees the old frames
    sprite_hdr_t pre_h;
    sprite_state_t pre_want = SPR_IDLE;
    bool pre_idle = false;
    int pre_fails = 0, open_fails = 0, read_fails = 0, gone = 0;
    bool still_on = false;       // a drawing of one frame is on: nothing more to read till something changes
    size_t frame_bytes = (size_t)s_w * s_h * 2;
    for (;;) {
        bigbuf_trim();   // big blocks nobody took in 3 s go back
        if (bounce && calm_connecting(live_state())) {   // a call connecting: its asks get internal RAM first (28 Dec 19:40:48)
            card_lock();
            heap_caps_free(bounce);   // the face reads straight in meanwhile; not taken again in the call (calm_iram_take_ok)
            bounce = NULL;
            card_unlock();
            use_log("pal: card-read buffer back for the call connecting (8 KB internal; free %u, largest %u)",
                    (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        }
        if (s_pick.pal[0] && s_pick.stopped_us && !s_face_new && esp_timer_get_time() - s_pick.stopped_us > PICK_KEEP_US)
            pick_free();   // Faces closed without a pick (or another face was picked): its start frame goes
        if (s_meas_kept.pal[0] && s_guest_off_us && esp_timer_get_time() - s_guest_off_us > 10000000)
            s_meas_kept.pal[0] = 0;   // only for a pick from that Faces visit (a face uploaded later is measured again)
        bool wd_release = false;   // the face watch: the pair taken back whole (a block of it missing, nothing lending)
        if (s_wd_kick) {   // the face watch: room, then the face opened again (s_reopen, set with it)
            s_wd_kick = false;
            s_compact_at = 0;
            frames_compact();
            if (s_wd_take) {   // nothing lends the face's pair (face_wd_tick checked): what's still out is stale
                s_wd_take = false;
                bsp_display_lock(-1);   // (the lend state's own lock: sprites_release_frames_for, sprites_lend_one)
                if (!s_rel_req && !s_one_req) {
                    bigbuf_fixed_lend(false);   // no borrower may take the pair now
                    s_one_no = false;
                    wd_release = !s_rel_gone && !s_one_gone &&   // (those two come back on their own paths below)
                                 (!s_buf[0] || !s_buf[1] || !s_dsc[0].data || !s_dsc[1].data);
                }
                bsp_display_unlock();
                if (wd_release) use_log("face watch: a frame block missing with nothing lent: the pair taken back");
            }
        }
        // ---- camera player mode: everything this task holds in PSRAM goes back while it plays
        // (and the face watch's taking back: let go whole, then rebuilt from the face's own blocks just below)
        if ((s_rel_req || wd_release) && !s_rel_gone) {
            int64_t h0 = esp_timer_get_time();
            pick_free();
            ra_stop();   // the read-ahead off this file before it closes
            if (f) fclose(f);
            f = NULL;
            vplay_close(vid);
            vid = NULL;
            bigbuf_drop(fade_from);
            fade_from = NULL;
            fade_left = 0;
            int64_t h1 = esp_timer_get_time();
            frames_release();   // (a block lent alone is already out: NULL)
            s_ho.t0 = 0;
            s_back_still = false;
            use_log("pal: handover: let go in %d ms (its file %d, blocks and lock %d)", (int)((esp_timer_get_time() - h0) / 1000),
                    (int)((h1 - h0) / 1000), (int)((esp_timer_get_time() - h1) / 1000));
            s_one_gone = s_one_req = false;
            s_one_back_since = 0;
            s_one_back_said = false;
            cur = SPR_COUNT;   // opened again from frame 0 after the rebuild
            frame = slot = 0;
            s_rel_gone = true;
        }
        if (s_rel_gone) {
            if (s_rel_req) {
                s_ho.t0 = 0;
                ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(pwrsleep_light_on() ? 1000 : 30));   // screen off over an app: 30 ms looks kept the chip up twice as long (30 Dec). Leaving that sleep pokes it
                continue;
            }
            if (!s_ho.t0) {
                s_ho.t0 = esp_timer_get_time();
                s_ho.tries = 0;
                s_back_ms = s_ho.t0 / 1000;
                s_back_moved_ms = 0;
            }
            // covered: all of it waits for the movement's end. In sight (the app is going down over it): its one picture now
            if (face_back_waits() && ((s_hold & HOLD_APP_OVER) || nav_sheet_covers_home())) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
            if (!s_ho.tries++) s_ho.wait = (int)((esp_timer_get_time() - s_ho.t0) / 1000);
            if (face_back_held()) { vTaskDelay(pdMS_TO_TICKS(30)); continue; }   // a call under Messages: after it (28 Dec)
            // a pal of another size chosen meanwhile (the one shown was hidden, 23 Dec 7:01 PM): the re-size below
            // makes the new pal's frames; rebuilding the old size first could wait for room forever
            if (!s_resize_w && !frames_rebuild()) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(FACE_RETRY_MS)); continue; }   // no room yet: the pal waits, never a crash
            frame_bytes = (size_t)s_w * s_h * 2;
            s_rel_gone = false;
            s_rebuilt_show = true;
            s_ho.blocks = esp_timer_get_time();
            s_ho.opened = 0;
        }
        // ---- a camera alert's still (27 Dec): one frame block lent, the face held on the frame it shows
        if (s_one_req && !s_one_gone) {
            int other = spr_one_slot(s_live_slot);
            bool two = s_buf[0] && s_buf[1] && s_buf[0] != s_buf[1];
            if (other < 0 || s_guest_img || !spr_one_ok(two, two ? bigbuf_cap(s_buf[other]) : 0, s_one_need)) {
                use_log("pal: can't lend one frame block (%s): the whole release instead", other < 0 ? "nothing shown" :
                        s_guest_img ? "switcher" : !two ? "one buffer" : "block too small");
                s_one_req = false;
                s_one_no = true;
            } else {
                bigbuf_drop(fade_from);   // a fade's snapshot: the face stands still now
                fade_from = NULL;
                fade_left = 0;
                bsp_display_lock(-1);   // nothing draws from it once it's lent (the shown frame is the other)
                lv_image_cache_drop(&s_dsc[other]);
                s_dsc[other].data = NULL;
                bsp_display_unlock();
                bigbuf_put(s_buf[other]);   // a free frame block for the still's bigbuf_get
                s_buf[other] = NULL;
                s_one_slot = other;
                s_one_gone = true;
                use_log("pal: one frame block lent (camera still), the face holds its frame");
            }
        }
        if (s_one_gone) {
            if (s_one_req) s_back_ms = esp_timer_get_time() / 1000;
            if (s_one_req || s_rel_req || face_back_held() || face_back_waits()) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(30)); continue; }   // held on the shown frame (or all of it goes, above; a call under Messages: after it)
            if (!s_one_back_since) s_one_back_since = esp_timer_get_time();
            uint8_t *b = bigbuf_face_get((size_t)s_w * s_h * 2, false, false);   // its own block back, never a new one
            // as frames_rebuild: past 2 s with no block (the still keeps it), one buffer serves both
            if (!b && esp_timer_get_time() - s_one_back_since > 2000000) {
                b = s_buf[s_one_slot ^ 1];
                use_log("pal: back with one frame buffer after the still (PSRAM largest %u KB)", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
            }
            if (!b) {
                if (!s_one_back_said) use_log("pal: its lent frame block isn't free yet: holding its frame");
                s_one_back_said = true;
                ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));   // (the block back wakes it)
                continue;
            }
            bsp_display_lock(-1);
            s_buf[s_one_slot] = b;
            s_dsc[s_one_slot].data = b;
            bsp_display_unlock();
            spans_full(s_one_slot);   // the block holds the still's pixels: the next frame into it writes whole rows
            s_one_gone = false;
            s_one_back_since = 0;
            s_one_back_said = false;
            use_log("pal: its frame block back after the still, moving again");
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
            ra_stop();   // the read-ahead off this file before it closes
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
        if ((s_lend || s_ra_drop) && s_ra[0]) {   // the Pals picker or a call wants the room: the read-ahead's blocks go
                                                   // (the face reads on, straight from the card)
            if (f) ra_detach(fileno(f));
            ra_free();
        }
        if (s_lend && (s_talk_still[0] || s_talk_still[1])) {   // ~870 KB lent to the Pals picker
            for (int i = 0; i < 2; i++) { heap_caps_free(s_talk_still[i]); s_talk_still[i] = NULL; }
            s_talk_still_dir[0] = 0;   // loaded again after the picker closes
        }
        // While a note records, the card belongs to the recorder: hold the
        // current frame instead of streaming 200 KB frames alongside it.
        if (s_close_req) {   // let go of every file so the folder can be renamed
            idle_cache_drop();   // the pal is being replaced
            pick_free();
            s_meas_kept.pal[0] = 0;
            ra_stop();   // the read-ahead off this file before it closes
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
        static TickType_t g_pace_t0;   // frame k due k * loop_ms / frames after this, as home's (27 Dec)
        static bool g_shown;
        static EXT_RAM_BSS_ATTR char g_pal[24];
        if (s_guest_gen != g_gen) {
            char pal[24];
            bsp_display_lock(-1);
            g_gen = s_guest_gen;
            bool any = s_guest_any;
            strlcpy(pal, s_guest_pal, sizeof(pal));
#if defined(CONFIG_PUFFS_TEAR_METER) && CONFIG_PUFFS_TEAR_METER
            ui_meas_drop_idle();   // the preview stopped or changed before its loop's end
#endif
            bsp_display_unlock();
            strlcpy(g_pal, pal, sizeof(g_pal));
            s_guest_off_us = pal[0] ? 0 : esp_timer_get_time();
            if (!pal[0] && s_pick.pal[0] && !s_pick.stopped_us) s_pick.stopped_us = esp_timer_get_time();   // kept for a pick (PICK_KEEP_US)
            else if (pal[0] && strcmp(pal, s_pick.pal)) pick_free();   // another face: the room goes back at once
            if (g_f) { fclose(g_f); g_f = NULL; g_own_back = true; }   // home's frame comes back once
            s_fr_tag[0] = s_fr_tag[1] = 0;   // the guest's frame numbers aren't home's
            if (s_fw != s_w || s_fh != s_h) { s_fw = s_w; s_fh = s_h; spans_full(0); spans_full(1); }   // home's size again
            g_frame = 0;
            g_shown = false;
            s_guest_ran = g_gen;   // (g_own_back is set above when home's frame is owed)
            if (pal[0]) {
                char path[96];
                snprintf(path, sizeof(path), "/sdcard/puffs/sprites/%s/idle.bin", pal);
                g_f = fopen(path, "rb");
                if (g_f && (fread(&g_h, sizeof(g_h), 1, g_f) != 1 || memcmp(g_h.magic, "PSPR", 4) || !hdr_kind_ok(&g_h) ||
                            ((g_h.w != s_w || g_h.h != s_h) && !(any && guest_fits(&g_h))) || g_h.frames == 0)) {
                    ESP_LOGI(TAG, "switcher: %s isn't %dx%d frames, its still stays", pal, s_w, s_h);
                    fclose(g_f);
                    g_f = NULL;
                }
                if (g_f) {
                    if (f) { ra_stop(); fclose(f); f = NULL; }   // home's row is opened again afterwards (and its palettes)
                    cur = SPR_COUNT;
                    s_from_mem = false;
                    bigbuf_drop(fade_from);
                    fade_from = NULL;
                    fade_left = 0;
                    s_fw = g_h.w;
                    s_fh = g_h.h;
                    spans_full(0);
                    spans_full(1);
                    boxes_load(fileno(g_f), &g_h);   // its stored boxes (home's file is closed; reopened, it loads its own)
                    g_pace_t0 = xTaskGetTickCount();
                    ESP_LOGI(TAG, "switcher: %s plays (PSRAM free %u KB, largest %u KB)", pal,
                             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
                }
            }
        }
        if (g_f) {
            if (s_guest_still || shot_held()) {   // the picker holds it: from here on when it lets go
                vTaskDelay(pdMS_TO_TICKS(15));
                g_pace_t0 = xTaskGetTickCount() - pdMS_TO_TICKS(face_due_ms(g_frame, g_h.loop_ms, g_h.frames));
                continue;
            }
            if (s_paused) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
            if (shot_held()) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }   // a screenshot: one frame for all its strips (27 Dec)
            int gfd = fileno(g_f);
            if (g_frame >= g_h.frames) {   // a loop played: the next from the last one's end, and its TE counts
                g_frame = 0;
                g_pace_t0 += pdMS_TO_TICKS(face_due_ms(g_h.frames, g_h.loop_ms, g_h.frames));
                board_te_counts_t tc = {0};
                bsp_display_lock(-1);
                bool te = board_te_take_kind(TE_K_PALS, &tc);
#if defined(CONFIG_PUFFS_TEAR_METER) && CONFIG_PUFFS_TEAR_METER
                ui_meas_end_as("faces preview", g_pal, NULL);   // the tear meter (28 Dec): a line a loop, as "pals: TE"
                if (g_shown && s_guest_gen == g_gen) ui_meas_begin_idle("faces preview");
#endif
                bsp_display_unlock();
                if (te)   // the preview's TE hold: over 5% too slow means it isn't working
                    use_log("pals: TE %u held (avg %u us), %u at once, %u too slow (%d%%), %u small, %u finger; %u us/row",
                            (unsigned)tc.held, (unsigned)(tc.held ? tc.hold_us / tc.held : 0), (unsigned)tc.at_once, (unsigned)tc.too_slow,
                            te_pace_slow_pct(tc.held, tc.at_once, tc.too_slow), (unsigned)tc.small, (unsigned)tc.finger, (unsigned)tc.us_row);
            }
            if (g_frame == 0 && !pal8_load(gfd, &g_h, false)) { fclose(g_f); g_f = NULL; g_own_back = true; continue; }   // v3: its palettes
            if (g_frame == 0) lseek(gfd, sizeof(g_h) + s_p8_len, SEEK_SET);
            bool ok;
            s_fr_tag[slot] = 0;   // set again below if this buffer gets this file's frame as made
            if (g_h.version == 2 || g_h.version == 3) {
                uint32_t len = 0;
                if (!s_stage) s_stage = heap_caps_malloc(STAGE_BYTES, MALLOC_CAP_SPIRAM);
                for (int i = 0; i < 2; i++)
                    if (!s_span[i]) {
                        s_span[i] = heap_caps_malloc(SPAN_BYTES, MALLOC_CAP_SPIRAM);
                        for (int y = 0; s_span[i] && y < 466; y++) { s_span[i][2 * y] = 0; s_span[i][2 * y + 1] = s_fw; }
                    }
                ok = s_stage && s_span[0] && s_span[1] && read_all(gfd, (uint8_t *)&len, 4) == 4 && len <= (size_t)s_fw * s_fh * 2 + s_fh * 4 &&
                     (g_h.version == 3 ? unpack8_stream(read_all_fn, gfd, len, slot, s_fw, s_fh, s_p8, s_p8_rows)
                                       : unpack_stream(read_all_fn, gfd, len, slot, s_fw, s_fh));
                if (ok && g_frame == vc_still_frame(g_h.frames)) meas_keep(g_pal, slot, s_fw, s_fh);   // before bottom_clean, as the card's rows
                if (ok) bottom_clean(slot, s_fw, s_fh);
            } else {
                ok = read_all(gfd, s_buf[slot], (size_t)s_fw * s_fh * 2) == (size_t)s_fw * s_fh * 2;
                s_clean[slot] = (face_box_t){ 0, 0, 0, 0 };   // (no bottom_clean for whole frames)
            }
            if (!ok) { fclose(g_f); g_f = NULL; g_own_back = true; s_fr_tag[0] = s_fr_tag[1] = 0; continue; }
            s_fr_tag[slot] = g_frame + 1;
            bsp_display_lock(-1);
            bool still = s_guest_still || shot_held();   // (a screenshot, read strip by strip, holds it too: 29 Dec, a card sliced)
            if (s_guest_gen == g_gen && s_guest_img && !still) {   // still wanted (a swipe stops it under this lock)
                bool first = !g_shown;
                if (first && s_guest_first) { lv_image_dsc_t gd = guest_dsc(slot); s_guest_first(&gd); }
                g_shown = true;
                guest_show(slot, first);
#if defined(CONFIG_PUFFS_TEAR_METER) && CONFIG_PUFFS_TEAR_METER
                if (first) ui_meas_begin_idle("faces preview");   // to its loop's end
#endif
            }
            bool kept = still;   // held meanwhile: this frame never showed, so the next one goes in its place
            bsp_display_unlock();
            pick_step(gfd, g_pal, &g_h, g_frame + 1);   // this face's start frame, a piece at a time
            if (!kept) slot ^= 1;
            g_frame++;
            // frame k due k * loop_ms / frames after the loop's start, one clock (27 Dec: was the whole-tick period
            // from each frame's start); behind, from now (as home's)
            TickType_t due = g_pace_t0 + pdMS_TO_TICKS(face_due_ms(g_frame, g_h.loop_ms, g_h.frames)), now_t = xTaskGetTickCount();
            bool delayed = (int32_t)(due - now_t) > 0;
            if (delayed) vTaskDelay(due - now_t);
            if (pal_frame_behind(delayed)) {
                vTaskDelay(1);
                g_pace_t0 = xTaskGetTickCount() - pdMS_TO_TICKS(face_due_ms(g_frame, g_h.loop_ms, g_h.frames));
            }
            continue;
        }

        // listening on home (BOOT, follow-up, hands-free): the listening row keeps
        // playing from the card under the bars (owner 9 Dec: the face moves),
        // read straight into PSRAM so Wi-Fi keeps its internal RAM
        bool listen_anim = !s_paused && s_hold == SPRITES_HOLD_TALK && s_want == SPR_LISTENING;
        s_lean = listen_anim;
        if (listen_anim && bounce) {
            card_lock();   // (not under the read-ahead's read)
            heap_caps_free(bounce);
            bounce = NULL;
            card_unlock();
        }
        if (s_face_new && !s_face_late_logged && esp_timer_get_time() - s_face_new_at > 3000000) {
            s_face_late_logged = true;   // why a chosen face isn't on screen yet
            use_log("pal: %s not shown 3 s after it was chosen (hold %x, paused %d, file %d)", s_pal, (unsigned)s_hold,
                    (int)s_paused, f != NULL);
        }
        if (shot_held()) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }   // a screenshot: no frame at all, whatever waits (27 Dec)
        // a sheet moving or over home holds even the one-off frames the hold below lets through (a new face's first, home's
        // own back after the guest): no card read, unpack or swap at all while Messages is out (Messages quiet, 27 Dec)
        if (!listen_anim && sheet_defers_one_off(s_paused || held(), sheet_held(), s_rebuilt_show, g_own_back, s_face_new, face_pending)) {
            if (s_ra[0]) {   // (as the cover hold below: the read-ahead's blocks and a cut fade's snapshot go meanwhile)
                if (f) ra_detach(fileno(f));
                ra_free();
            }
            if (fade_from) { bigbuf_drop(fade_from); fade_from = NULL; fade_left = 0; }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (s_back_still && (!face_back_waits() || listen_anim || s_face_new || face_pending)) s_back_still = false;
        if (s_back_still && !s_paused && !held()) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }   // (held anyway: below)
        if ((s_paused || held()) && !listen_anim && !g_own_back && !s_rebuilt_show && !s_face_new && !face_pending) {
            // a persistent hold (a panel, the chat, a quick ask): no card reads
            // for a while, so the internal DMA read buffer goes back to Wi-Fi
            if ((s_hold & ~7u) && bounce) {
                card_lock();
                heap_caps_free(bounce);
                bounce = NULL;
                card_unlock();
            }
            // covered for a while (an app, Messages, the record screen, a camera, a note, a call): the read-ahead's
            // 128-192 KB go too, made again when the face next plays (27 Dec 2:17 PM: PSRAM at 9 KB under Music's
            // Speakers sheet, then a freeze). Not for a pull, a screenshot, a quick ask or a sync (short, or own reads)
            if ((s_hold & RA_COVER_HOLDS) && s_ra[0]) {
                if (f) ra_detach(fileno(f));
                ra_free();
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
        if (want == SPR_SLEEP && !low) want = SPR_IDLE;   // asleep it's under the rest cover: nothing of its own to show
        // One rule for every change of state: the same clip plays on, no fade and no start again
        if (want != cur && cur != SPR_COUNT && f && !vid && !s_reopen && !s_face_new && !low) {
            clips_look();
            if (face_same_clip(s_clip, cur, want)) cur = want;
        }
        if (want != cur || !f || (want == SPR_SLEEP && low != cur_low) || s_reopen) {
            if (s_face_new) face_pending = true;   // this opening is the new face's: its first frame shows everywhere
            s_reopen = false;
            cur_low = low;
            // a new state (not the first): fade from the picture on screen now
            if (cur != SPR_COUNT && want != cur && s_buf[slot ^ 1]) {
                // a pooled block if one waits; freed outright after (an app opened just after a wake wants the room). Only
                // with room for it (27 Dec 14:42: "9 failed allocs (last 288800 B)", the fade's ask with the face's two
                // frame blocks in use: each one woke the rescue and gave the last-resort block away): no room, no fade.
                // Asked only if it fits now (a free frame block, a pooled one, or the heap's largest piece with 64 KB
                // over): never a failed allocation, never the rescue
                if (!fade_from) fade_from = bigbuf_get_if_room((size_t)s_w * s_h * 2, 64 * 1024);
                if (fade_from) { memcpy(fade_from, s_buf[slot ^ 1], (size_t)s_w * s_h * 2); fade_left = FADE_FRAMES; }
            }
            still_on = false;
            ra_stop();   // the read-ahead off this file before it closes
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
            s_wd_nofile = !f;
            if (f) gone = 0;
            if (!f && sprites_is_drawing(s_pal) && ++gone > 3 && s_real_face[0]) {   // its file is gone: the last face
                use_log("pal: the drawing's file is gone: %s again", s_real_face);
                gone = 0;
                if (sprites_preview_pal(s_real_face)) continue;
            }
            if (!f) {
                if (s_rebuilt_show) frames_compact();   // coming back short of room (27 Dec): room, and soon again
                vTaskDelay(pdMS_TO_TICKS(s_rebuilt_show ? FACE_RETRY_MS : 1000));
                continue;
            }
            if (s_rebuilt_show) s_ho.opened = esp_timer_get_time();
            if (cur == SPR_IDLE && want == SPR_IDLE) idle_cache_try(fileno(f), s_pal);
            s_ra_end = boxes_load(fileno(f), &h);   // (the read-ahead is stopped: frame 0 seeks below)
            if (!pal8_load(fileno(f), &h, sleep_dim))   // version 3's palettes (27 Dec); its frames won't unpack without
                ESP_LOGW(TAG, "%s: palettes unreadable", s_pal);
            s_from_mem = cur == SPR_IDLE && s_idle_mem && !strcmp(s_idle_pal, s_pal);
            // 27 Dec 9:16: Juniper picked, her first frame in 344 ms, but her loop opens with ~0.5 s of still frames:
            // a pick starts where the loop moves (only a pick: not a wake, a state change or a loop's restart)
            // 27 Dec: picked in Faces with its start frame read there: no profile read, no walk, no first card read
            pick_use = face_pending && cur == SPR_IDLE && !vid && !sleep_dim && pick_ready(s_pal, &h) && (h.version == 2 || s_p8_rows);
            if (pick_use) start_at = 0;
            else start_at = face_pending && cur == SPR_IDLE && !vid ? voicechat_face_start(s_pal, h.frames) : 0;
        }
        if (still_on && !g_own_back && !s_rebuilt_show && !face_pending && !s_face_new && !s_ov_on && !s_r2_on && !s_voice_on && !s_ov_reset) {
            s_frame_ms = esp_timer_get_time() / 1000;   // (it's on: the face watch has nothing to mend)
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        TickType_t t0 = xTaskGetTickCount();
        int fd = fileno(f);   // frames are read with read(): stdio would fetch them in small pieces
        static int64_t loop_t0;
        static TickType_t pace_t0;
        if (frame == h.frames && loop_t0 && n_loop_read) {   // one line per finished loop
            char line[112], te[136] = "";   // and its timing (27 Dec): read, unpack, box, draw, glass; late frames, longest gap
            board_te_counts_t tc = {0};
            bsp_display_lock(-1);
            face_timing_line(line, sizeof(line), s_ft, s_ft_late, s_ft_gap_ms);
            if (board_te_take(&tc))   // the TE hold (CONFIG_PUFFS_LCD_TE_WAIT): over 5% too slow means it isn't working
                snprintf(te, sizeof(te), "pal: TE %u held (avg %u us), %u at once, %u too slow (%d%%), %u small, %u no pulse, %u finger; %u us/row",
                         (unsigned)tc.held, (unsigned)(tc.held ? tc.hold_us / tc.held : 0), (unsigned)tc.at_once, (unsigned)tc.too_slow,
                         te_pace_slow_pct(tc.held, tc.at_once, tc.too_slow), (unsigned)tc.small, (unsigned)tc.no_pulse, (unsigned)tc.finger, (unsigned)tc.us_row);
#if defined(CONFIG_PUFFS_TEAR_METER) && CONFIG_PUFFS_TEAR_METER
            // the tear meter (27 Dec): one "tear: face loop <pal>" line a loop on settled home, and the next loop
            // begun; any other movement takes its place (ui_meas_begin_idle)
            ui_meas_end_as("face loop", s_pal, NULL);
            // (28 Dec: it asked !voicechat_on(), which is always true since Classic went, so no loop was ever measured;
            // now it is the talking bar itself. One loop a minute, every loop during a "face" show: two lines each)
            static int64_t s_tear_loop;
            int64_t tl_now = esp_timer_get_time();
            if (cur == SPR_IDLE && nav_on_home() && !voicechat_moving() &&
                (!s_tear_loop || tl_now - s_tear_loop > 60000000LL || tl_now < s_loops_until) &&
                ui_meas_begin_idle("face loop")) s_tear_loop = tl_now;
#endif
            bsp_display_unlock();
            if (te[0]) ESP_LOGI(TAG, "%s (period %u us)", te, (unsigned)tc.period_us);
            ESP_LOGI(TAG, "%s (%s)", line, s_boxes ? "stored boxes" : "boxes compared");
            ESP_LOGI(TAG, "%s: loop %d ms (target %d), %d frames, %s read %d ms/frame%s; internal RAM free %u KB (lowest %u KB), PSRAM free %u KB",
                     NAMES[cur], (int)((esp_timer_get_time() - loop_t0) / 1000), h.loop_ms, h.frames, s_from_mem ? "memory" : "card",
                     (int)(loop_read_us / n_loop_read / 1000), bounce ? "" : " (no read buffer)",
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
            static int64_t s_said_loop;   // and in the log every 5 minutes: the 32 KB stage mustn't slow the face
            if (!s_said_loop || esp_timer_get_time() - s_said_loop > 300000000LL ||
                (s_saved_pal[0] && strcmp(s_saved_pal, s_pal)) || esp_timer_get_time() < s_loops_until) {   // every loop during a "face" show
                s_said_loop = esp_timer_get_time();
                use_log("pal: %s %s loop %d ms (target %d), %d frames, %s read %d ms a frame through a %d KB stage", s_pal, NAMES[cur],
                        (int)((esp_timer_get_time() - loop_t0) / 1000), h.loop_ms, h.frames, s_from_mem ? "memory" : "card",
                        (int)(loop_read_us / n_loop_read / 1000), STAGE_BYTES / 1024);
                use_log("%s", line);   // where the loop's time went (27 Dec), right under it
                if (te[0]) use_log("%s", te);
            }
        }
        if (vid && frame == h.frames && loop_t0)
            ESP_LOGI(TAG, "%s: video loop %d ms (target %d), last picture decode %d ms + scale %d ms",
                     NAMES[cur], (int)((esp_timer_get_time() - loop_t0) / 1000), h.loop_ms,
                     vplay_last_decode_us(vid) / 1000, vplay_last_convert_us(vid) / 1000);
        if (frame == 0 || frame == h.frames) {
            loop_t0 = esp_timer_get_time();
            pace_t0 = t0;   // the frame clock's start (frame k due k * loop_ms / frames after it)
            loop_read_us = n_loop_read = 0;
            bsp_display_lock(-1);   // the timing line's counts start again (draw and glass are the LVGL task's)
#if defined(CONFIG_PUFFS_TEAR_METER) && CONFIG_PUFFS_TEAR_METER
            if (frame == 0) ui_meas_drop_idle();   // a row begun afresh (rest, a wake, a new face): not the loop being measured
#endif
            memset(s_ft, 0, sizeof(s_ft));
            bsp_display_unlock();
            s_ft_late = s_ft_gap_ms = 0;
            frame = 0;
            off_t at = sizeof(h) + s_p8_len;   // frame 0 (version 3: after its palettes)
            if (pick_use) {   // its start frame is in memory: the read-ahead starts at the frame after it
                at = s_pick.at + (off_t)s_pick.len;
                frame = s_pick.start;
                pace_t0 = t0 - pdMS_TO_TICKS(face_due_ms(s_pick.start, h.loop_ms, h.frames));
                start_at = 0;
            } else if (start_at) {   // a picked face: from its start=N (the loop comes round to frame 0 as ever)
                off_t o = frame_at(fd, &h, start_at, frame_bytes);
                if (o > 0) { at = o; frame = start_at; pace_t0 = t0 - pdMS_TO_TICKS(face_due_ms(start_at, h.loop_ms, h.frames)); }   // the clock as if from frame 0
                start_at = 0;
            }
            src_seek(fd, at, sizeof(h) + s_p8_len, !vid && !s_from_mem && h.frames > 1);   // aligned; read ahead unless a clip or memory plays
            s_idle_pos = at;
        }
        int64_t r0 = esp_timer_get_time();
        s_card_us = 0;   // the frame's card time (aligned_read): read = card + unpack
        size_t got = 0;
        bool ok;
        s_fr_tag[slot] = 0;   // set again below if this buffer gets this file's frame as made
        if (vid) {
            ok = vplay_frame(vid, (uint16_t *)s_buf[slot], s_w, s_h);
            for (int y = 0; ok && s_span[slot] && y < s_h; y++) { s_span[slot][2 * y] = 0; s_span[slot][2 * y + 1] = s_w; }
            if (!ok) { vplay_close(vid); vid = NULL; ok = true; frame = 0; continue; }   // broken clip: back to frames
        } else if (h.version == 2 || h.version == 3) {
            uint32_t len = 0;
            bool p8 = h.version == 3;   // 27 Dec: a byte a pixel through the band palettes (s_p8, pal8_load)
            if (!s_stage) s_stage = stage_make();
            for (int i = 0; i < 2; i++)   // spans start "whole row", so the first frames clear any old picture
                if (!s_span[i]) {
                    s_span[i] = heap_caps_malloc(SPAN_BYTES, MALLOC_CAP_SPIRAM);
                    for (int y = 0; s_span[i] && y < s_h; y++) { s_span[i][2 * y] = 0; s_span[i][2 * y + 1] = s_w; }
                }
            if (s_ov_reset && s_span[0] && s_span[1]) {   // overlay just went off: clear whole rows twice (both buffers)
                for (int i = 0; i < 2; i++)
                    for (int y = 0; y < s_h; y++) { s_span[i][2 * y] = 0; s_span[i][2 * y + 1] = s_w; }
                s_ov_reset = false;
                s_fr_tag[0] = s_fr_tag[1] = 0;
            }
            if (pick_use) {   // (frame is s_pick.start, set above)
                ok = s_span[0] && s_span[1] && (p8 ? s_p8_rows && unpack8_rows(s_pick.buf, s_pick.len, slot, s_w, s_h, s_p8, s_p8_rows)
                                                   : unpack_rows(s_pick.buf, s_pick.len, slot, s_w, s_h));
                pick_shown = ok;
                pick_use = false;
                pick_free();   // once: a failed one reads from the card at the reopen
            } else {
            ok = s_stage && s_span[0] && s_span[1] && src_read(fd, &len, 4) == 4 && len <= (size_t)s_w * s_h * 2 + s_h * 4 &&
                 (p8 ? s_p8_rows && (s_ra_on && !s_from_mem ? unpack8_ring(len, slot, s_w, s_h, s_p8, s_p8_rows)
                                                            : unpack8_stream(src_read, fd, len, slot, s_w, s_h, s_p8, s_p8_rows))
                     : (s_ra_on && !s_from_mem ? unpack_ring(len, slot, s_w, s_h) : unpack_stream(src_read, fd, len, slot, s_w, s_h)));
            }
            if (ok && face_pending && strcmp(s_head_dir, s_dir) && head_from((const uint16_t *)s_buf[slot], s_w, s_h)) {
                strlcpy(s_head_dir, s_dir, sizeof(s_head_dir));   // a pick: the head from the frame about to show, not the
                head_push();                                       // card's middle frame (load_talk_stills, 100-200 ms)
            }
            if (ok) bottom_clean(slot, s_w, s_h);
            if (ok && sleep_dim && !p8) dim_spans(slot, s_w, s_h);   // (version 3: its palettes were dimmed instead)
        } else {
            got = src_read(fd, s_buf[slot], frame_bytes);
            ok = got == frame_bytes;
            s_clean[slot] = (face_box_t){ 0, 0, 0, 0 };   // (no bottom_clean for whole frames)
        }
        if (ok && !vid) s_fr_tag[slot] = frame + 1;
        int64_t read_us = esp_timer_get_time() - r0;
        face_tstat_add(&s_ft[FT_READ], s_card_us);
        face_tstat_add(&s_ft[FT_UNPACK], read_us - s_card_us);
        int read_ms = (int)((esp_timer_get_time() - r0) / 1000);
        int card_ms = (int)(s_card_us / 1000), unpack_ms = read_ms > card_ms ? read_ms - card_ms : 0;
        loop_read_us += esp_timer_get_time() - r0;
        n_loop_read++;
        vTaskDelay(1);   // 1 ms between frames: other card users get the FatFs lock even when the card is behind (23 Dec 12:05 PM)
        if (frame == 0 && esp_timer_get_time() < s_loops_until)
            use_log("pal: %s restart read %d ms (frame 0, %s)" ": card %d ms, unpack %d ms", s_pal, read_ms, s_from_mem ? "memory" : "card",
                    card_ms, unpack_ms);
        if (!ok) {
            if ((s_face_new || face_pending) && !read_fails++)
                use_log("pal: %s frame %d of %d didn't read (%s, errno %d, from %s)", s_pal, frame, h.frames, NAMES[cur], errno,
                        s_from_mem ? "memory" : "card");
            ra_stop();   // the read-ahead off this file before it closes
            fclose(f);
            f = NULL;
            s_wd_readfail = true;
            if (s_rebuilt_show) {   // coming back and its first frame won't read (27 Dec 14:42: PSRAM 30 KB): room, and
                frames_compact();   // again in FACE_RETRY_MS, till it's back (never a hot loop, never given up)
                vTaskDelay(pdMS_TO_TICKS(FACE_RETRY_MS));
            }
            continue;
        }
        read_fails = 0;
        s_wd_readfail = false;
        if (fade_left > 0 && fade_from) {
            blend565((uint16_t *)s_buf[slot], fade_from, (size_t)s_w * s_h, fade_left * 32 / (FADE_FRAMES + 1));
            s_fr_tag[slot] = 0;   // a blend: no longer the frame as made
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
        int64_t d0 = esp_timer_get_time();   // draw: the wait for the glass (LVGL holds the lock while it draws) and the swap
        bsp_display_lock(-1);
        bool first = face_pending;
        show_slot(slot, first);
        bsp_display_unlock();
        g_own_back = false;
        s_home_frames++;   // (nav.c's "face held" per Messages motion)   // home's own picture is back after the switcher's pal
        still_on = h.frames == 1 && !vid && fade_left == 0 && s_live_slot == slot;
        int draw_ms = (int)((esp_timer_get_time() - d0) / 1000);
        {   // a "face" command's window: every frame that came 1.3x late (frame, gap, read), at most 40 a window
            static int64_t last_shown;
            static int n_late;
            int64_t now = esp_timer_get_time();
            int want_ms = h.frames ? h.loop_ms / h.frames : 0;
            if (last_shown && now - last_shown < 3000000) {   // this loop's late frames and longest gap (the timing line,
                int64_t gap_us = now - last_shown;            // 27 Dec; frame 0's is the wrap; over 3 s: held or paused)
                if (h.frames && gap_us * 10 * h.frames > (int64_t)h.loop_ms * 1000 * 13) s_ft_late++;
                if (gap_us / 1000 > s_ft_gap_ms) s_ft_gap_ms = (int)(gap_us / 1000);
            }
            if (now >= s_loops_until) n_late = 0;
            else if (last_shown && want_ms && n_late < 40) {
                int gap = (int)((now - last_shown) / 1000);
                if (gap * 10 > want_ms * 13) {
                    n_late++;
                    use_log("pal: %s frame %d late: %d ms (want %d), read %d ms" " (card %d, unpack %d, draw %d, ahead %u KB)", s_pal, frame,
                            gap, want_ms, read_ms, card_ms, unpack_ms, draw_ms, ra_ahead_kb());
                }
            }
            last_shown = now;
        }
        if (first) {
            face_pending = false;
            s_face_new = false;
            int vis = 0, n = 0;
            for (int m = 0; m < 2; m++) if (s_mirror[m]) { n++; vis += lv_obj_is_visible(lv_obj_get_parent(s_mirror[m])); }
            s_first_shown_us = esp_timer_get_time();
            use_log("pal: %s first frame shown %d ms after it was chosen (%dx%d; home face %d of %d seen; %s)", s_pal,
                    (int)((s_first_shown_us - s_face_new_at) / 1000), s_w, s_h, vis, n, pick_shown ? "Faces" : "card");   // Faces: from its copy (s_pick)
            pick_shown = false;
        }
        if (s_rebuilt_show) {
            s_rebuilt_show = false;
            s_back_still = true;   // (its loop, read-ahead and small pictures once nothing moves)
            use_log("pal: back (camera player closed %d ms ago)", (int)((esp_timer_get_time() - s_rel_back_at) / 1000));
            if (s_ho.t0 && s_ho.opened)
                use_log("pal: handover: back, waited %d ms, its blocks %d (%d tries, lock %d), file %d, picture %d (card %d, unpack %d), shown %d",
                        s_ho.wait, (int)((s_ho.blocks - s_ho.t0) / 1000) - s_ho.wait, s_ho.tries, s_ho.lock, (int)((s_ho.opened - s_ho.blocks) / 1000),
                        read_ms, card_ms, unpack_ms, draw_ms);
            s_ho.t0 = 0;
        }
        slot ^= 1;
        frame++;
        // frame k is due k * loop_ms / frames after the loop's start (face_pace_logic.h, 27 Dec: whole-ms
        // periods made a 7600 ms loop of 114 frames take 7524). If the card or the drawing is slow, it just
        // plays slower: behind, it lets a tick pass before it wants the display lock again and counts from
        // now (lock_fair_logic.h)
        TickType_t due = pace_t0 + pdMS_TO_TICKS(face_due_ms(frame, h.loop_ms, h.frames)), now_t = xTaskGetTickCount();
        bool delayed = (int32_t)(due - now_t) > 0;
        if (delayed) vTaskDelay(due - now_t);
        if (pal_frame_behind(delayed)) {
            vTaskDelay(1);
            pace_t0 = xTaskGetTickCount() - pdMS_TO_TICKS(face_due_ms(frame, h.loop_ms, h.frames));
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
    bool ok = fread(h, sizeof(*h), 1, f) == 1 && !memcmp(h->magic, "PSPR", 4) && hdr_kind_ok(h) &&
              h->w > 0 && h->w <= 466 && h->h > 0 && h->h <= 466;
    fclose(f);
    return ok;
}

bool sprites_pal_present(const char *pal)
{
    sprite_hdr_t h;
    return storage_ready() && read_hdr(pal, &h);   // any size: a different one restarts the player (below)
}

const char *sprites_pal(void) { return s_pal; }
const char *sprites_face(void) { return sprites_is_drawing(s_pal) && s_real_face[0] ? s_real_face : s_pal; }

// Runs in the player task with no file open: frees everything sized to the old pal (both frame
// buffers, the spans, the packed-frame stage, the talk stills, the idle cache), then takes the
// new size. The picture shows nothing for the moment in between, under the display lock.
static bool resize_buffers(int nw, int nh)
{
    ra_free();   // the read-ahead's blocks back first (the player closed its file before)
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
        s_buf[i] = bigbuf_face_get((size_t)nw * nh * 2, true, true);
        if (!s_buf[i]) return false;
    }
    // the read stage and row spans now too, while the old face's room is free: made later, after the new face's
    // talk stills and idle loop had taken the big blocks, the stage didn't fit and no frame could be read until
    // Faces lent the stills back
    if (!s_stage) s_stage = heap_caps_malloc(STAGE_BYTES, MALLOC_CAP_SPIRAM);   // (the same size for every face: kept)
    if (!s_stage) return false;
    for (int i = 0; i < 2; i++) {
        s_span[i] = heap_caps_malloc(SPAN_BYTES, MALLOC_CAP_SPIRAM);
        if (!s_span[i]) return false;
        for (int y = 0; y < nh; y++) { s_span[i][2 * y] = 0; s_span[i][2 * y + 1] = nw; }
    }
    s_w = s_fw = nw;
    s_h = s_fh = nh;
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

// The owner's saved face (NVS "pal"): what "face back" returns to after a "face <name>" show (nav.c, 26 Dec)
const char *sprites_saved_pal(void) { return s_saved_pal[0] ? s_saved_pal : s_pal; }
// save: remembered as the owner's choice (NVS). A screen command's show (sprites_preview_pal) never is.
static bool set_pal(const char *pal, bool save)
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
    if (!save && !s_saved_pal[0]) strlcpy(s_saved_pal, s_pal, sizeof(s_saved_pal));   // the one before any show: the boot's own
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
    use_log("pal: %s %s (hold %x, paused %d%s)", s_pal, save ? "chosen" : "shown, not saved", (unsigned)s_hold, (int)s_paused,
            resize ? ", new size" : "");
    if (!sprites_is_drawing(s_pal)) strlcpy(s_real_face, s_pal, sizeof(s_real_face));
    if (save) {
        strlcpy(s_saved_pal, s_pal, sizeof(s_saved_pal));
        nvs_handle_t n;
        if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) {
            nvs_set_str(n, sprites_is_drawing(s_pal) ? "draw" : "pal", s_pal);
            if (!sprites_is_drawing(s_pal)) nvs_erase_key(n, "draw");   // (none: nothing to do)
            nvs_commit(n);
            nvs_close(n);
        }
    }
    ESP_LOGI(TAG, "pal: %s", s_pal);
    single_check();
    return true;
}
bool sprites_set_pal(const char *pal) { return set_pal(pal, true); }
bool sprites_preview_pal(const char *pal) { return set_pal(pal, false); }

// into: a buffer of the caller's (cap bytes, 27 Dec: the Pals sheet's kept preview block), else one of its own
static uint8_t *load_still_into(const char *path, int *w, int *h, bool player, uint8_t *into, size_t cap)
{
    sprite_hdr_t hd;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    bool hdr_ok = fread(&hd, sizeof(hd), 1, f) == 1 && !memcmp(hd.magic, "PSPR", 4) && hdr_kind_ok(&hd) &&
                  hd.w > 0 && hd.w <= 466 && hd.h > 0 && hd.h <= 466;
    fclose(f);
    if (!hdr_ok) return NULL;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    size_t bytes = (size_t)hd.w * hd.h * 2;
    if (into && bytes > cap) { close(fd); return NULL; }
    if (into) memset(into, 0, bytes);
    uint8_t *buf = into ? into : heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM), *stage = NULL;
    bool ok = buf && lseek(fd, sizeof(hd), SEEK_SET) == sizeof(hd);
    if (!buf) ESP_LOGW(TAG, "still %s: no room for %u KB (PSRAM largest %u KB)", path, (unsigned)(bytes / 1024),
                       (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    uint16_t p8_rows = 0;
    uint8_t p8_bands = 0;
    if (ok && hd.version == 3) {   // 27 Dec: its palettes (PSRAM, up to 4 KB) and a row of indexes (stage)
        ok = p8_head(fd, hd.h, &p8_rows, &p8_bands) &&
             (stage = heap_caps_malloc(P8_TABLE_BYTES(p8_bands) + 468, MALLOC_CAP_SPIRAM)) != NULL &&
             p8_tables(fd, p8_bands, (uint16_t *)stage) > 0;
    }
    if (ok && hd.version == 3) {   // the middle frame's rows, as version 2 below
        uint32_t len = 0;
        uint8_t *idx = stage + P8_TABLE_BYTES(p8_bands);
        for (int skip = vc_still_frame(hd.frames); ok && skip > 0; skip--)
            ok = read(fd, &len, 4) == 4 && len <= bytes + hd.h * 4 && lseek(fd, len, SEEK_CUR) > 0;
        ok = ok && read(fd, &len, 4) == 4 && len <= bytes + hd.h * 4;
        for (int y = 0; ok && y < hd.h; y++) {
            uint8_t rh[4];
            if (read(fd, rh, 4) != 4) { ok = false; break; }
            uint16_t x0 = rh[0] | rh[1] << 8, n = rh[2] | rh[3] << 8;
            if (x0 + n > hd.w) { ok = false; break; }
            if (n && read_all_b(fd, idx, n, player) != (size_t)n) { ok = false; break; }
            p8_row((uint16_t *)buf + (size_t)y * hd.w + x0, idx, n, (uint16_t *)stage + (size_t)(y / p8_rows) * 256);
        }
    } else if (ok && hd.version == 2) {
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
    if (!ok) { if (buf != into) heap_caps_free(buf); return NULL; }
    *w = hd.w;
    *h = hd.h;
    return buf;
}
static uint8_t *load_still_file(const char *path, int *w, int *h, bool player)
{
    return load_still_into(path, w, h, player, NULL, 0);
}

// First idle frame of a pal as a still picture (PSRAM, w x h RGB565), for the
// Pals app and the Apps tile. Free with heap_caps_free.
// Where the art is in a face's frame, from the middle idle frame's rows read one at a time (a 1 KB row, never a
// whole still): the home face's place can't wait on a 290 KB block of PSRAM (23 Dec 5:56 PM: PSRAM's largest block
// was 280 KB, the 380 px still didn't load, and one face showed in the last one's place). Packed (version 2) and
// indexed (version 3, 27 Dec) sets only.
// 27 Dec: a version 3 face's palettes for measuring (4 KB of PSRAM's bss, no block to find) and a row of its indexes.
// One caller (voicechat.c's bake, on the LVGL task).
static _lock_t s_meas_lock;   // two callers since 29 Dec: home's placing (the LVGL task) and the picker's (its own)
static EXT_RAM_BSS_ATTR uint16_t s_meas_p8[P8_BANDS_MAX * 256 + 234];
static bool measure(const char *pal, int *w, int *h, int box[4]);
bool sprites_measure(const char *pal, int *w, int *h, int box[4])
{
    _lock_acquire(&s_meas_lock);
    bool ok = measure(pal, w, h, box);
    _lock_release(&s_meas_lock);
    return ok;
}
static bool measure(const char *pal, int *w, int *h, int box[4])
{
    if (!storage_ready() || !pal || !*pal) return false;
    if (!strcmp(s_meas_kept.pal, pal)) {   // measured as it played in Faces (meas_keep): no card at the pick
        *w = s_meas_kept.w;
        *h = s_meas_kept.h;
        memcpy(box, s_meas_kept.box, sizeof(s_meas_kept.box));
        ESP_LOGI(TAG, "measure: %s from Faces' preview", pal);
        return true;
    }
    char path[96];
    snprintf(path, sizeof(path), "/sdcard/puffs/sprites/%s/idle.bin", pal);
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    sprite_hdr_t hd;
    bool ok = read(fd, &hd, sizeof(hd)) == sizeof(hd) && !memcmp(hd.magic, "PSPR", 4) && hdr_kind_ok(&hd) && hd.version >= 2 &&
              hd.w > 0 && hd.w <= 466 && hd.h > 0 && hd.h <= 466;
    uint16_t row[466];
    uint16_t *p8 = NULL, p8_rows = 0;   // version 3: its palettes (s_meas_p8)
    uint8_t p8_bands = 0;
    if (ok && hd.version == 3)
        ok = p8_head(fd, hd.h, &p8_rows, &p8_bands) && p8_tables(fd, p8_bands, p8 = s_meas_p8) > 0;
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
        int nb = p8 ? n : n * 2;   // version 3: a byte a pixel
        if (y & 1) { ok = lseek(fd, nb, SEEK_CUR) > 0; continue; }   // every other row, as the stills were measured
        if (p8) {
            uint8_t *idx = (uint8_t *)(p8 + P8_BANDS_MAX * 256);
            if (read(fd, idx, n) != n) { ok = false; break; }
            p8_row(row, idx, n, p8 + (size_t)(y / p8_rows) * 256);
        } else if (read(fd, row, n * 2) != n * 2) { ok = false; break; }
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

// The same into the caller's buffer (cap bytes): only a square one fits (27 Dec, the Pals sheet's kept block)
bool sprites_load_preview_into(const char *pal, uint16_t *into, size_t cap, int *side)
{
    if (!storage_ready() || !into) return false;
    char path[96];
    int w = 0, h = 0;
    snprintf(path, sizeof(path), "/sdcard/puffs/sprites/%s/preview.bin", pal);
    if (!load_still_into(path, &w, &h, false, (uint8_t *)into, cap)) return false;
    *side = w;
    return w == h;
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

// The fallback face (pal_fallback_pick: Ollie, else the first face on the card by name) into out; false when
// the card has none. The boot's fallback and hiding the face showing (sync.c) both use it (27 Dec: one scan)
bool sprites_fallback_pal(char *out, size_t n)
{
    static EXT_RAM_BSS_ATTR char names[24][24];
    const char *ptr[24];
    int k = 0;
    DIR *d = opendir("/sdcard/puffs/sprites");
    struct dirent *e;
    sprite_hdr_t hd;
    while (d && (e = readdir(d)) && k < 24) {
        if (e->d_name[0] == '.' || strchr(e->d_name, '.') || strlen(e->d_name) >= sizeof(s_pal) || !read_hdr(e->d_name, &hd)) continue;
        strlcpy(names[k], e->d_name, sizeof(names[k]));
        ptr[k] = names[k];
        k++;
    }
    if (d) closedir(d);
    int i = pal_fallback_pick(ptr, k);
    if (i < 0) return false;
    strlcpy(out, names[i], n);
    return true;
}
// The boot's fallback face: opens its idle.bin into *f and points s_pal/s_dir at it
static bool pal_fallback_open(FILE **f, char *path, size_t path_n)
{
    if (!sprites_fallback_pal(s_pal, sizeof(s_pal))) return false;
    snprintf(s_dir, sizeof(s_dir), "/sdcard/puffs/sprites/%s", s_pal);
    snprintf(path, path_n, "%s/idle.bin", s_dir);
    *f = fopen(path, "rb");
    return *f != NULL;
}

// The face watch (28 Dec, face_watch_logic.h face_wd_step), rewritten for the arena: LVGL task, display lock held.
// Only when nothing borrows the face (no arena holder, no one-block lend, not the Pals picker), home settled with no
// app, sheet, hold or player over it, and no install, call, recording, quick ask, clip or camera: no face frame for
// FACE_WD_MS takes the face's own pair back (the player task, s_wd_take) and reloads it, at most every 30 s; three
// in 5 min and it stops till an app closes
static face_wd_t s_wd;
static bool s_wd_app_was;
static unsigned s_rel_who;   // (defined with the lends below)
static void face_wd_tick(lv_timer_t *tm)
{
    (void)tm;
    int64_t now = esp_timer_get_time() / 1000;
    const char *app = nav_app_name();   // Music, Settings, the drawer...: never over one
    bool closed = s_wd_app_was && !app;
    s_wd_app_was = app != NULL;
    bool unlent = !s_rel_who && !s_rel_req && !s_one_req && !s_lend;   // the arena lends nothing (an install's included)
    bool busy = ota_pulling() || live_busy() || calm_call_live(live_state()) || audio_note_active() || camplay_busy() ||
                talk_busy() || cam_alert_showing();
    bool eligible = s_active && s_img && !app && unlent && !busy && !s_paused && !s_hold && !s_guest_img && !s_wd_take &&
                    !pwrsleep_light_on() && !avatar_rest_stage() && lv_obj_is_visible(s_img) && nav_home_settled();
    int r = face_wd_step(&s_wd, eligible, closed, now, s_frame_ms);
    if (r == FACE_WD_WAIT) return;
    use_log("face watch: %s — reloaded (last frame %d s; PSRAM %u, largest %u KB)",
            face_wd_reason(s_rel_gone || s_one_gone, s_rel_failed, s_wd_nofile, s_wd_readfail),
            s_frame_ms ? (int)((now - s_frame_ms) / 1000) : -1,
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    if (r == FACE_WD_FIRE_LAST)
        use_log("face watch: %d reloads in %d min, no more tries till an app closes", FACE_WD_MAX, FACE_WD_WINDOW_MS / 60000);
    s_wd_take = true;
    s_reopen = true;
    s_wd_kick = true;
    sprites_poke();
}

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
        char saved[24];
        size_t len = sizeof(saved);
        sprite_hdr_t hd;
        if (nvs_get_str(n, "pal", saved, &len) == ESP_OK && read_hdr(saved, &hd)) strlcpy(s_pal, saved, sizeof(s_pal));
        strlcpy(s_real_face, s_pal, sizeof(s_real_face));
        len = sizeof(saved);
        if (nvs_get_str(n, "draw", saved, &len) == ESP_OK && sprites_is_drawing(saved)) {   // a drawing on home (29 Dec)
            if (home_drawing_there(saved) && read_hdr(saved, &hd)) strlcpy(s_pal, saved, sizeof(s_pal));
            else use_log("pal: the drawing on home is gone: %s again", s_pal);
        }
        nvs_close(n);
    }
    snprintf(s_dir, sizeof(s_dir), "/sdcard/puffs/sprites/%s", s_pal);
    char path[96];
    snprintf(path, sizeof(path), "%s/idle.bin", s_dir);
    FILE *f = fopen(path, "rb");
    // one freeze: the built-in face, if it's on the card; if not, the saved one rather than a blank home
    if (!f && s_safe_mode == 1 && nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) {
        char saved[24];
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
    if (!f) {   // the saved face and the built-in one are both off the card: another face rather than none
        char want[24];
        strlcpy(want, s_pal, sizeof(want));
        if (pal_fallback_open(&f, path, sizeof(path)))
            use_log("pal: %s isn't on the card: %s instead", want, s_pal);
    }
    if (!f) {
        ESP_LOGI(TAG, "no sprites at %s; using the drawn critter", s_dir);
        return false;
    }
    sprite_hdr_t h;
    bool ok = fread(&h, sizeof(h), 1, f) == 1 && !memcmp(h.magic, "PSPR", 4) && hdr_kind_ok(&h) &&
              h.w > 0 && h.w <= 466 && h.h > 0 && h.h <= 466;
    fclose(f);
    if (!ok) {
        ESP_LOGW(TAG, "%s is not a Puffs sprite file", path);
        return false;
    }
    s_w = s_fw = h.w;
    s_h = s_fh = h.h;
    for (int i = 0; i < 2; i++) {
        s_buf[i] = bigbuf_face_get((size_t)s_w * s_h * 2, false, true);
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
    lv_timer_create(face_wd_tick, FACE_RETRY_MS, NULL);   // the face watch (28 Dec)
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
    s_clips_dir[0] = 0;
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
static unsigned s_rel_who;   // SPR_LEND_* bits (callers hold the display lock)
unsigned sprites_lent_to(void) { return s_rel_who; }
void sprites_release_frames_for(unsigned who, bool on)
{
    unsigned was = s_rel_who, now = spr_lend_next(was, who, on, s_active);   // (giving back always goes through)
    if (now == was) return;   // asked twice, or given back twice: nothing changes
    s_rel_who = now;
    static const char *const NAME[] = { "camera player", "Gallery", "Gallery picture", "Apps drawer", "Music", "install", "drawer icons" };
    int b = 0;
    while (b < 6 && !((who >> b) & 1u)) b++;
    if (!was && now) use_log("pal: freed (%s)", NAME[b]);
    else if (was && !now) use_log("pal: coming back (%s closed)", NAME[b]);
    else use_log("pal: %s %s, still lent (holders %x)", NAME[b], on ? "joins" : "done", now);
    if (!now) s_rel_back_at = esp_timer_get_time();
    s_rel_req = now != 0;
    bigbuf_fixed_lend(now != 0 || s_one_req);   // borrowers may take the face's pair only while it's lent
}
void sprites_release_frames(bool on) { sprites_release_frames_for(SPR_LEND_CAMERA, on); }
// One frame block for a camera alert's still (27 Dec): see sprites.h. The player task checks again (sprites_one_state)
bool sprites_lend_one(bool on, size_t need)
{
    if (!on) { s_one_req = false; bigbuf_fixed_lend(s_rel_who != 0); sprites_poke(); return true; }
    uint8_t *b0 = s_buf[0], *b1 = s_buf[1];
    bool two = b0 && b1 && b0 != b1;
    if (s_rel_req || s_rel_gone || !s_active || s_guest_img || s_live_slot < 0 ||
        !spr_one_ok(two, two ? (bigbuf_cap(b0) < bigbuf_cap(b1) ? bigbuf_cap(b0) : bigbuf_cap(b1)) : 0, need))
        return false;
    s_one_no = false;
    s_one_need = need;
    s_one_req = true;
    bigbuf_fixed_lend(true);
    sprites_poke();
    return true;
}
int sprites_one_state(void) { return s_one_gone ? 1 : s_one_no ? -1 : 0; }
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
