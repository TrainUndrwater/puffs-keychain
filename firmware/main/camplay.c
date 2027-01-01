// camplay.c: camera clips that play, a frame at a time (camplay.h says how)
#include "bigbuf.h"
#include "jpeg_mem.h"    // jpeg_mem_internal: the decoder's tables in internal RAM
#include "live.h"
#include "calm_call_logic.h"   // a call connecting: the decoder's internal tables go (28 Dec)
#include "psram_top.h"   // psram_malloc_if_room (27 Dec)
#include "mem_note.h"   // the clip's ~430 KB buffers are the pool's (handed on to the face, not freed); bigbuf_put frees any other
#include "camplay.h"
#include "mac_status.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "bsp/esp-bsp.h"
#include "cam_alert_logic.h"
#include "camplay_logic.h"
#include "gallery_logic.h"   // gallery_folder
#include "clip8.h"
#include "clip8_logic.h"
#include "talk.h"
#include "watch.h"
#include "sprites.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "esp_jpeg_dec.h"
#include "draw_logic.h"
#include "esp_attr.h"
#include "storage.h"
#include "sync.h"
#include "perf.h"
#include "use_log.h"
#include "ui_meas.h"   // the tear meter's clip line (27 Dec)

static const char *TAG = "camplay";
#define GAP_MS 50    // the Mac's frames are 0.1 s apart; played at 2x so it reads as motion (19 Dec)
#define THUMB_PX 72
// Full-size frames come as JPEGs (~20 KB, decoded here in a few tens of ms) instead of 166 KB of
// raw pixels, which arrived at about half a frame a second (18 Dec). An older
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
    int side, gen, next, n, ready, passes;   // passes: times round   // ready: the buffer index waiting for the screen, else -1
    bool on;
    uint16_t *held;       // the buffer the worker is filling (it frees it if the clip stopped meanwhile)
    bool raw;             // this clip has no JPEG frames (an older event): raw ones
    int64_t due;
    bool still;           // one picture (CAMPLAY_STILL): f=still, shown, then it stops
    int saved;            // frames 0..saved-1 of this pass written to the SD card as they came from the Mac
    int64_t pass_t0;      // when this pass's first frame was asked for
    int pass_ms;          // its frames' fetch + decode time, summed (the fps log)
    bool worker;          // this pass is the watch worker's (frames from the Mac, or no room for the player's JPEG)
    int t_n, t_fetch, t_dec;   // frames fetched, and their fetch and decode ms summed (the clip time line)
    int shown;            // the display lock's again: frames put on screen, and when (clip_log)
    int64_t start_at, first_at, last_at;
    int re_n;             // the rounds after the first, from the card: frames shown since then, and the time of its second (clip_log)
    int64_t re_at;
    bool f_late;          // the last frame was waited for from the Mac
    int f_fetch, f_dec;   // the last frame's own (why the clip stood still)
    int stood;            // the longest one frame stayed, and why (clip_log)
    const char *stood_why;
    int t_lock;           // ms the frames waited for the display lock, summed
    int gap;              // ms from one frame's ask to the next: GAP_MS, or an animated drawing's own (its "done" file)
    bool idx;             // its frames are kept a byte a pixel (NN.idx, clip8.h): no JPEG to unpack
} s;
static int clip_gap(const char *id, int *frames, bool *idx);   // (below, with the card's files)

// The clip player (22 Dec: clips ran at a median 2.8 fps, 126-162 ms a frame from the card, all on the watch worker
// on core 0, where LVGL's own drawing of each frame and Wi-Fi preempt it). A task on core 1 now reads the card and
// decodes, so the next frame decodes while LVGL puts this one on the glass, and the worker keeps downloading meanwhile.
// The worker still fetches the still, raw frames and frames that aren't on the card (from the Mac).
static TaskHandle_t s_player;
static void poke_player(void) { if (s_player) xTaskNotifyGive(s_player); }
static void player_task(void *arg);

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void lock(void) { if (!s_mu) s_mu = xSemaphoreCreateMutex(); xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }

#define CLIP_STOOD_MS 1000
static unsigned s_pf_hits;   // frames the reader (pf_task) had ready: the clip's time line says how many
// Did it really play, and how fast: one line a clip, however soon it's closed (20 Dec: 25 frames took 14.6 s for a day,
// and only a clip watched to its end said so)
static void clip_log(void)
{
    // s.on, not s.img: a player's image deleted first (deleted_cb) cleared s.img and its clip said nothing (26 Dec:
    // five one-buffer clips with no "frames shown")
    if ((!s.on && !s.shown) || s.still || s.side < CAM_STILL_PX) return;   // (played to its end: off, and shown)
    int ms = (int)(s.last_at - s.first_at);
    char re[24] = "";   // the first time round waits on the Mac's frames; the second, from the card, is what a clip can do
    if (s.re_n > 2 && s.last_at > s.re_at) snprintf(re, sizeof(re), ", replay %.1f fps", (s.re_n - 2) * 1000.0f / (int)(s.last_at - s.re_at));
    use_log("camera clip: %d frames shown, %.1f fps, the first %d ms after its start%s", s.shown,
            s.shown > 1 && ms > 0 ? (s.shown - 1) * 1000.0f / ms : 0.0f, s.shown ? (int)(s.first_at - s.start_at) : -1, re);
    char line[128];
    lock();
    camplay_time_line(line, sizeof(line), s.t_n, s.t_fetch, s.t_dec, s.t_lock, s.shown, ms);
    unlock();
    use_log("%s; %u read ahead", line, s_pf_hits);   // where each frame's time went: the card or the Mac, the decoder, the screen
    s_pf_hits = 0;
    const int tail = s.shown ? (int)(now_ms() - s.last_at) : 0;   // its last picture, till it was closed
    if (tail > s.stood) { s.stood = tail; s.stood_why = s.on ? "waiting for the next frame as it closed" : "it had ended"; }
    if (s.stood >= CLIP_STOOD_MS) use_log("camera clip: stood still %d ms: %s", s.stood, s.stood_why);
    s.shown = 0;
}
static void release(bool put_back)   // display lock held: the clip stops, its buffers go
{
    clip_log();
    ui_meas_end("camera clip");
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
        if (s.px[k] && s.px[k] != s.held) bigbuf_put(s.px[k]);
        s.px[k] = NULL;
    }
    s.front = -1;
    unlock();
    poke_player();   // its JPEG buffer goes too
}

static void deleted_cb(lv_event_t *e)   // the image is going: so does the clip (nothing to put back)
{
    if (lv_event_get_target(e) == s.img) { s.img = NULL; release(false); }
}

static int s_retry;   // tries of the same frame from the Mac (camplay_fetch)

static uint16_t *s_pre[2];   // camplay_reserve: the full clip's buffers, taken before the player slides in
static char s_pair_id[24];   // the clip waiting for its second buffer (the pal's frames to go), and since when
static int64_t s_pair_since;
static int s_cap_side;   // camplay_cap_next: the next CAMPLAY_FULL start plays no bigger than this
void camplay_cap_next(int side) { s_cap_side = side; }
// A clip's frame block (~430 KB): a free frame block or the pool's, else the heap only if it fits with a round-up's
// spare, so the ask never fails (27 Dec: "psram rescue: 4 failed allocs (last 434328 B)" right after a clip
// saved, each failure waking mem_rescue and giving its reserve away). NULL: the caller's 352 px / one-buffer / still path
#define CAM_ASK_SPARE PSRAM_ROOM_SPARE   // 16 KB: covers the round-up to a whole frame (3.7 KB) and the heap's own bytes
static uint16_t *cam_ask(size_t n) { return bigbuf_get_if_room(n, CAM_ASK_SPARE); }
void camplay_start(lv_obj_t *img, const char *id, camplay_size_t size, const void *restore)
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
    int cap = size == CAMPLAY_FULL ? s_cap_side : 0;   // a Gallery drawing open at 352 px plays at 352 (its frames shrunk)
    s_cap_side = 0;
    if (cap > 0 && cap < side) side = cap;
    int bufs = size == CAMPLAY_STILL ? 1 : 2;
    size_t free_now, largest;
    bigbuf_room_pic(&free_now, &largest);   // the face's or Alerts' block let go counts (handed over as it is), and the kept one
    bool pre = size == CAMPLAY_FULL && s_pre[0] && !cap;   // already taken (camplay_reserve)
    if (!pre && side == CAM_ALERT_PX && !camplay_fits(free_now, largest, side, bufs)) {   // over Music, say
        ESP_LOGW(TAG, "%s: PSRAM free %u KB (largest %u KB): 352 px buffers", id, (unsigned)(free_now / 1024), (unsigned)(largest / 1024));
        side = CAM_STILL_PX;
    }
    bool one = !pre && cap && camplay_bufs(free_now, largest, side, bufs, true) == 1;   // one buffer rather than still
    if (!pre && !one && !camplay_fits(free_now, largest, side, bufs)) {
        ESP_LOGW(TAG, "%s: PSRAM free %u KB: no clip, the still stays", id, (unsigned)(free_now / 1024));
        use_log("camera clip: no room, the still stays (PSRAM free %u KB, largest %u KB)", (unsigned)(free_now / 1024), (unsigned)(largest / 1024));
        return;
    }
    size_t bytes = (size_t)side * side * 2;
    // 16-byte aligned: the JPEG decoder writes straight into them. A still needs one. Taken ahead by the player's
    // slide (camplay_reserve): those, the first frame decoded into the one not on screen
    uint16_t *a, *b;
    if (size == CAMPLAY_FULL && side == CAM_ALERT_PX && s_pre[0]) {
        a = s_pre[0]; b = s_pre[1];
        if (!b) {   // one taken ahead (it holds the still: on screen), the other now that the pal's frames are gone
            b = a;
            a = cam_ask(bytes + 16);
            if (!a) {   // the pal's frames not let go yet: keep the still's buffer, the caller tries again in 1 s
                if (strcmp(s_pair_id, id) || now_ms() - s_pair_since > 5000) { snprintf(s_pair_id, sizeof(s_pair_id), "%s", id); s_pair_since = now_ms(); }
                int waited = (int)(now_ms() - s_pair_since);
                unsigned blk = (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024);
                if (!camplay_pair_gives_up(waited) && !camplay_pair_futile(sprites_active(), sprites_frames_released())) {
                    s_pre[0] = b;
                    ESP_LOGW(TAG, "%s: second buffer not yet (PSRAM largest %u KB)", id, blk);
                    return;
                }
                // 22 Dec: PSRAM in pieces after a call (largest 288 KB), so the second 430 KB never came and
                // the clip never started in 5 tries. Past a second: the still's buffer alone plays it
                a = b; b = NULL;
                use_log("camera clip: one buffer, no room for its pair in %d ms (PSRAM largest %u KB)", waited, blk);
            }
        }
        s_pair_id[0] = 0;
        s_pre[0] = s_pre[1] = NULL;
    } else {
        a = cam_ask(bytes + 16);   // the kept block first
        b = size == CAMPLAY_STILL || one ? NULL : cam_ask(bytes + 16);
    }
    if (a && !b && size == CAMPLAY_FULL) {   // PSRAM tight (19 Dec: the still showed, the clip never
        // started): play from one buffer rather than not at all; a frame may tear while it decodes
        ESP_LOGW(TAG, "%s: one buffer only (PSRAM largest %u KB)", id, (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        perf_note("{\"k\":\"camplay_onebuf\",\"psram_largest_kb\":%u}", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    } else if (!a || (!b && size != CAMPLAY_STILL)) {
        bigbuf_put(a); bigbuf_put(b);
        ESP_LOGW(TAG, "%s: no room to play (%u KB; PSRAM largest %u KB)", id, (unsigned)(2 * bytes / 1024),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        // 21 Dec: a card tapped right after a call showed its still and never played, with nothing in the
        // log (PSRAM largest 288 KB then); the next one says so
        use_log("camera clip: no room to play %d px (PSRAM largest %u KB)", side, (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        perf_note("{\"k\":\"camplay_noroom\",\"psram_largest_kb\":%u}", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        return;
    }
    s.img = img;
    s.restore = restore;
    s.shown = 0;
    s.re_n = 0;
    s.stood = 0;
    s.t_lock = 0;
    s.start_at = now_ms();
    if (size == CAMPLAY_FULL) ui_meas_begin("camera clip");   // to its release (tear meter, 27 Dec)
    for (int k = 0; k < 2; k++)
        s.dsc[k] = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = side, .h = side, .stride = side * 2 },
            .data_size = bytes, .data = NULL };
    s.px[0] = a; s.px[1] = b;
    s.dsc[0].data = (const uint8_t *)a; s.dsc[1].data = (const uint8_t *)b;
    s.front = -1;
    lv_obj_add_event_cb(img, deleted_cb, LV_EVENT_DELETE, &s);
    int frames = 0;
    bool idx = false;
    int gap = clip_gap(id, &frames, &idx);   // (the SD card, outside the lock; before it's on: the player starts at once)
    lock();
    s.gap = gap;
    s.idx = idx && size == CAMPLAY_FULL;
    snprintf(s.id, sizeof(s.id), "%s", id);
    s.side = side;
    s.raw = size == CAMPLAY_THUMB;   // thumbnails stay raw (10 KB)
    s.still = size == CAMPLAY_STILL;
    s.next = 0;
    s.n = s.idx ? frames : 0;   // (an .idx clip's count is known: no look past the last each time round)
    s.passes = 0;
    s.ready = -1;
    s.on = true;
    s.due = 0;
    s.saved = 0;
    s.worker = false;
    s.t_n = s.t_fetch = s.t_dec = 0;
    unlock();
    // core 1, out of LVGL's and Wi-Fi's way. Made once; its stack in PSRAM, only its task block (~350 B) internal
    if (!s_player && xTaskCreatePinnedToCoreWithCaps(player_task, "camplay", 6144, NULL, 3, &s_player, 1, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_player = NULL;   // the worker plays it all, as before
        ESP_LOGW(TAG, "no clip player task: the watch worker plays clips");
    }
    poke_player();
    if (s_wake) s_wake();   // the first frame now: the worker could be asleep for up to 0.5 s (18 Dec, slow)
    ESP_LOGI(TAG, "%s playing at %d px", id, side);
    if (side != CAM_ALERT_PX) use_log("camera clip: playing at %d px (PSRAM largest %u KB)", side, (unsigned)(largest / 1024));
}

bool camplay_playing(const lv_obj_t *img) { return img && img == s.img; }
uint16_t *camplay_reserve(void)
{
    if (!s_pre[0]) {
        size_t bytes = (size_t)CAM_ALERT_PX * CAM_ALERT_PX * 2;
        // One buffer is enough for the slide: the still goes in it. The pal's frames are still held then (player mode
        // frees them once it lands), so the pair often doesn't fit yet (20 Dec: free 995 KB, largest 720 KB:
        // the 352 px still slid at 12 fps); the second is taken at camplay_start, after the pal let go.
        size_t free_now, largest;
        bigbuf_room_pic(&free_now, &largest);   // the block kept from boot counts: the still never falls to 352 for a hole
        if (!camplay_fits(free_now, largest, CAM_ALERT_PX, 1)) return NULL;
        s_pre[0] = cam_ask(bytes + 16);
        if (!s_pre[0]) return NULL;
        bigbuf_room(&free_now, &largest);
        if (camplay_fits(free_now, largest, CAM_ALERT_PX, 1))
            s_pre[1] = cam_ask(bytes + 16);
    }
    return s_pre[1] ? s_pre[1] : s_pre[0];
}
void camplay_unreserve(void)
{
    for (int k = 0; k < 2; k++) { bigbuf_put(s_pre[k]); s_pre[k] = NULL; }
}
void camplay_adopt(uint16_t *px) { camplay_unreserve(); s_pre[0] = px; }
uint16_t *camplay_unadopt(void) { uint16_t *p = s_pre[1] ? NULL : s_pre[0]; if (p) s_pre[0] = NULL; return p; }
uint16_t *camplay_take_frame(lv_obj_t *img, int *side)
{
    if (!img || img != s.img) return NULL;
    uint16_t *p = NULL;
    lock();
    int f = s.front;
    if (f >= 0 && s.px[f] && s.px[f] != s.held) { p = s.px[f]; s.px[f] = NULL; *side = (int)s.dsc[f].header.w; }
    unlock();
    camplay_stop(img);   // the other buffer goes (this one is the caller's now)
    return p;
}
const uint16_t *camplay_frame(const lv_obj_t *img, int *side)
{
    if (!img || img != s.img || s.front < 0) return NULL;
    *side = (int)s.dsc[s.front].header.w;
    return (const uint16_t *)s.dsc[s.front].data;
}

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
    // the player's frames (from the card) aren't the worker's to wait for
    if (s.on && !s.held && (s.worker || s.raw || s.still || !s_player)) {   // a frame waiting for the screen (ready) too: it napped the whole 500 ms after every frame,
        int64_t d = s.ready >= 0 ? 0 : s.due - now_ms();   // so clips ran at 1.7 fps (20 Dec: not playing)
        ms = d < 10 ? 10 : d > 500 ? 500 : (int)d;
    }
    unlock();
    return ms;
}

// The JPEG as it comes in (only the worker uses it). 27 Dec: no longer taken at boot and kept (128 KB all day);
// taken from PSRAM's top at a clip's or drawing's first frame (psram_top_alloc: the same end each time, so it leaves no
// hole between the frame blocks: 26 Dec, "no room for its JPEG, largest 25 KB" left a drawing still), and freed after
// the idle minute (idle_release). No room even after the frame pool's spares go: that clip's still stays, as before
static uint8_t *s_jpg;
static int64_t s_jpg_used;   // when the worker last read or decoded a JPEG (ms)

#define CAMDIR STORAGE_ROOT "/puffs/cams"

// An animated drawing's clip id: "g" + its gallery number (8 digits). Its frames live with the drawing in the gallery,
// so the cameras' 48 h prune (CAMDIR only) never touches them, and nothing is ever asked of the Mac for them
bool camplay_gallery_clip(const char *id)
{
    if (!id || id[0] != 'g' || strlen(id) != 9) return false;
    for (int i = 1; i < 9; i++) if (id[i] < '0' || id[i] > '9') return false;
    return true;
}
static void clip_path(char *p, size_t n, const char *id, const char *leaf)
{
    if (camplay_gallery_clip(id)) snprintf(p, n, STORAGE_ROOT "/puffs/%s/a%s/%s", gallery_folder(strtoul(id + 1, NULL, 10)), id + 1, leaf);
    else snprintf(p, n, CAMDIR "/%s/%s", id, leaf);
}
static void frame_path(char *p, size_t n, const char *id, int i)
{
    char leaf[12];
    snprintf(leaf, sizeof(leaf), "%02d.jpg", i);
    clip_path(p, n, id, leaf);
}
// only with room (27 Dec: failed 128 KB asks with PSRAM at 99 KB gave away the last-resort block)
static uint8_t *jpg_take(void)
{
    for (int k = 0; k < 2; k++) {
        if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= JPG_MAX + PSRAM_ROOM_SPARE) {
            uint8_t *p = psram_top_alloc(JPG_MAX);
            if (p) { ESP_LOGI(TAG, "clip JPEG buffer taken (%d KB, from the top)", JPG_MAX / 1024); return p; }
        }
        if (!k) bigbuf_trim_all();   // the frame pool's spares, once, before giving up
    }
    return NULL;
}
static bool jpg_buf(void) { s_jpg_used = now_ms(); if (!s_jpg) s_jpg = jpg_take(); return s_jpg != NULL; }

// frame i of id from the card into s_jpg: its length, 0 if the card doesn't have it
static int card_read(const char *id, int i)
{
    if (!storage_ready() || !cam_alert_id_ok(id) || !jpg_buf()) return 0;
    char p[96];
    frame_path(p, sizeof(p), id, i);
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
    clip_path(p, sizeof(p), id, "done");
    FILE *f = storage_ready() ? fopen(p, "r") : NULL;
    if (!f) return -1;
    long long t = 0;
    int n = -1;
    if (fscanf(f, "%lld %d", &t, &n) != 2) n = -1;
    fclose(f);
    if (at) *at = t;
    return n;
}
// an animated drawing's gap between frames: the third number of its "done" file (ms), else GAP_MS; how many frames, and
// whether they're a byte a pixel (its fourth number, their side: drawings since 29 Dec; older ones are JPEGs)
static int clip_gap(const char *id, int *frames, bool *idx)
{
    if (!camplay_gallery_clip(id)) return GAP_MS;
    char p[96];
    clip_path(p, sizeof(p), id, "done");
    FILE *f = storage_ready() ? fopen(p, "r") : NULL;
    if (!f) return GAP_MS;
    long long t = 0;
    int n = 0, gap = 0, side = 0;
    int got = fscanf(f, "%lld %d %d %d", &t, &n, &gap, &side);
    fclose(f);
    *frames = n;
    *idx = got == 4 && n > 0 && side == CLIP8_SIDE;
    return got >= 3 && gap >= 20 && gap <= 2000 ? gap : GAP_MS;
}

// A frame that came from the Mac goes onto the card as it plays (do it once: Messages, a replay or
// the stack's card then reads the card, not the Wi-Fi, 18 Dec)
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
// The alert's still on the card (18 Dec): saved as it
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

// The clip coming onto the card now, and how many of its frames are there: it plays behind the download (GF, 20 Dec:
// the task that downloads is the one that plays, so nothing moved until all 25 frames were in)
static char s_coming[24];
static int s_have;
static bool s_go;   // enough of it is there to play on without standing still (camplay_go)
static void coming(const char *id, int have)
{
    lock();
    if (!have) s_go = false;
    snprintf(s_coming, sizeof(s_coming), "%s", id);
    s_have = have;
    unlock();
    poke_player();   // a frame landed: the clip playing behind the download goes on
}

bool camplay_cached(const char *id)   // any task: the clip can play from the card (all of it there, or its start)
{
    if (!id || !*id) return false;
    if (camplay_gallery_clip(id)) return card_frames(id, NULL) > 0;   // an animated drawing: whole on the card, or nothing
    lock();
    bool k = known(id) || (s_go && s_have > 0 && !strcmp(s_coming, id));
    unlock();
    return k;
}

static bool (*s_yield)(void);
void camplay_set_yield(bool (*f)(void)) { s_yield = f; }
static bool frame_saved(const char *path) { struct stat st; return stat(path, &st) == 0 && st.st_size > 4; }   // whole: renamed into place
static void cache_clip(const char *id);
// 31 Dec: the still came ~4 s before its clip was made (3 of the day's last 5 alerts), the one try found no frame, and the
// clip then waited out cam_alert's 8 s and came a request and a decode at a time (424-557 ms a frame). Tried again each
// second while the alert is up; so is one cut short. (the watch worker's own, no lock)
#define LATER_MS   1000
#define LATER_FOR  20000
static char s_later[24];
static int64_t s_later_at, s_later_end;
void camplay_cache(const char *id)   // the watch worker only (its JPEG buffer, and it plays the clip)
{
    if (!id || !*id) return;
    cache_clip(id);
    coming("", 0);   // whole, or stopped: a clip already on carries on by itself
    const int64_t t = now_ms();
    if (known(id)) { if (!strcmp(s_later, id)) s_later[0] = 0; return; }
    if (strcmp(s_later, id) || t > s_later_end) { snprintf(s_later, sizeof(s_later), "%s", id); s_later_end = t + LATER_FOR; }
    s_later_at = t + LATER_MS;
}
void camplay_cache_later(void)
{
    const int64_t t = now_ms();
    if (!*s_later || t < s_later_at) return;
    if (t > s_later_end) { s_later[0] = 0; return; }
    char id[24];
    snprintf(id, sizeof(id), "%s", s_later);
    camplay_cache(id);
}
// One frame of the download is in: onto the card, and the clip on screen goes on. false: stop here
#define CLIP_FRAMES 25   // a clip's, until the Mac says (an older Mac never does)
typedef struct { const char *id, *dir; int64_t t0; int i, got, first, total, bytes; bool stop; } clip_dl_t;
static bool clip_frame_in(void *ctx, int i, int total, char *jpg, int n)
{
    clip_dl_t *d = ctx;
    char p[160], tmp[168];
    s_jpg_used = now_ms();     // in use: the minute's release never takes it mid-download
    if (i >= STILL_I || n <= 4 || (uint8_t)jpg[0] != 0xFF || (uint8_t)jpg[1] != 0xD8) return false;
    snprintf(p, sizeof(p), "%s/%02d.jpg", d->dir, i);
    snprintf(tmp, sizeof(tmp), "%s.part", p);
    FILE *f = fopen(tmp, "wb");
    if (!f) { d->stop = true; return false; }
    bool ok = fwrite(jpg, 1, n, f) == (size_t)n;
    fclose(f);
    if (!ok || rename(tmp, p) != 0) { unlink(tmp); d->stop = true; return false; }
    const int ms = (int)(now_ms() - d->t0);
    if (d->first < 0) d->first = ms;
    d->i = i + 1;
    d->got++;
    d->bytes += n;
    d->total = total;
    const int of = total ? total : CLIP_FRAMES;
    const bool go = camplay_go(i + 1, of, d->got, ms);
    lock();
    const bool starts = go && !s_go;
    s_go = s_go || go;
    unlock();
    if (starts) use_log("camera clip: may start, %d of %d frames in, %d ms after asking (%d ms a frame)", i + 1, of, ms, ms / d->got);
    coming(d->id, i + 1);
    lock();
    bool on = s.on;
    unlock();
    if (on) camplay_fetch();   // the clip on screen: its next frame, if due, between two downloads
    if (i + 1 == total) return false;   // the last
    if ((s_yield && s_yield()) || talk_busy()) d->stop = true;   // a video you opened, or an ask has the Wi-Fi: carry on next time
    return !d->stop;
}
static void cache_clip(const char *id)
{
    if (!id || !cam_alert_id_ok(id) || known(id) || !storage_ready()) return;
    if (card_frames(id, NULL) > 0) { remember(id); return; }   // 0: only the still is there so far (no Mac needed for this)
    if (!sync_connected() || talk_busy() || mac_known_offline() || !jpg_buf()) return;   // (the Mac off: no clip to be had, and Puffs' own alerts have none)
    char dir[64], p[160], path[80];
    mkdir(CAMDIR, 0775);
    snprintf(dir, sizeof(dir), CAMDIR "/%s", id);
    mkdir(dir, 0775);
    clip_dl_t d = { .id = id, .dir = dir, .t0 = now_ms(), .first = -1 };
    int i = 0, had = 0, asks = 0;
    if (strcmp(s_later, id)) mem_note("clip save begins");   // (not again at each later try)
    for (; i < 100; i++) {
        if (s_yield && s_yield()) return;   // a video you opened, or the screen in use: that first
        snprintf(p, sizeof(p), "%s/%02d.jpg", dir, i);
        if (i < STILL_I && frame_saved(p)) { had++; coming(id, i + 1); continue; }   // from a download cut short: on from there
        if (d.total && i >= d.total) break;
        if (talk_busy()) return;   // an ask has the Wi-Fi: carry on next time
        s_jpg_used = now_ms();
        // the rest of it in one answer (an older Mac ignores "all": one frame)
        snprintf(path, sizeof(path), "/camera/frame?id=%s&i=%d&f=jpg&all=1", id, i);
        int st = 0;
        d.i = i;
        asks++;
        watch_request_frames(path, i, (char *)s_jpg, JPG_MAX, 4000, &st, clip_frame_in, &d);
        if (d.total && d.i >= d.total) { i = d.i; break; }   // whole
        if (d.stop) return;
        if (d.i == i) {
            // only the Mac saying "no such frame" ends the clip. A timeout or a dropped answer is not
            // the end (19 Dec: the driveway clip never moved; a short pass was kept as the clip)
            if (st == 404) break;
            ESP_LOGW(TAG, "%s: clip to the card stopped at frame %d (status %d): next try goes on", id, i, st);
            perf_note("{\"k\":\"camcache_fail\",\"frame\":%d,\"status\":%d}", i, st);
            return;
        }
        i = d.i - 1;   // (the loop's own step: the next one still to come)
    }
    // no frames yet: the Mac can send the still before the clip is made (faster alerts, 19 Dec), so
    // it's asked for again (camplay_cache_later); never remembered as done with nothing
    if (i == 0) { rmdir(dir); return; }
    remember(id);
    card_done(id, i);
    ESP_LOGI(TAG, "%s: %d frames on the card in %d ms", id, i, (int)(now_ms() - d.t0));
    use_log("camera clip saved: %d frames in %d ms, the first %d ms, %d there already, %d KB in %d asks", i, (int)(now_ms() - d.t0), d.first, had,
            d.bytes / 1024, asks);
    mem_note("clip saved");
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

// the screen pass's Nest player step when no camera alert is in the stack (both steps refused): the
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
void camplay_progress(bool *passed_once, long long *since_frame_ms)
{
    lock();
    *passed_once = !s.on || s.still || s.passes >= 1;   // (no clip playing: nothing to wait for)
    int64_t at = s.last_at > s.start_at ? s.last_at : s.start_at;
    *since_frame_ms = s.on ? (long long)(now_ms() - at) : 0;
    unlock();
}
// Keeps the screen awake (main.c): a clip for its first CAMPLAY_AWAKE_PASSES times round; after that the screen times out
// as usual and sleep ends the loop (cam_alert.c), so it never runs on forever under the Z's
bool camplay_holds_awake(void) { lock(); bool on = s.on && s.passes < CAMPLAY_AWAKE_PASSES; unlock(); return on; }

// JPEG -> RGB565 (little-endian, as LVGL draws it) into px; false if it isn't one we can use.
// The decoder's own RGB565 output came out wrong on the glass (owner's photo, 18 Dec:
// orange as yellow, grey as purple, a pink dot grid; the Mac's frames were right). So it decodes
// to plain RGB888, 8 or 16 lines at a time into a small buffer (~14 KB), and we pack 565 ourselves.
static uint8_t *s_blk;
static int s_blk_len;
// One decoder for every frame (memory audit 19 Dec): opening it per frame took its tables from internal
// RAM 10+ times a second during a clip. Kept while in use, closed with s_jpg after a minute idle.
static jpeg_dec_handle_t s_dec;
// Two tasks decode: watch's worker (clips, Messages' stills) and Cameras' own (Today's pictures, the player's still).
// The decoder and its block are one at a time, the minute-idle release included.
static SemaphoreHandle_t s_dec_mu;
static StaticSemaphore_t s_dec_mu_buf;
__attribute__((constructor)) static void dec_mu_make(void) { s_dec_mu = xSemaphoreCreateMutexStatic(&s_dec_mu_buf); }   // before any task
static bool decode_locked(const uint8_t *in, int len, uint16_t *px, int side, int *got_side);
static bool decode_crop(const uint8_t *, int, uint16_t *, int, int, draw_row_fn, void *);
static bool s_bigger;   // decode_locked: the frame is bigger than the buffer (a 464 px frame, 352 px buffers)
static int s_dec_gen;    // (under s_dec_mu) the clip this frame is for, 0: not a clip's; that clip stopped: the decode stops too
static bool dec_stale(void) { return s_dec_gen && s_dec_gen != *(volatile int *)&s.gen; }
static bool decode_sz(const uint8_t *in, int len, uint16_t *px, int side, int *got_side, int gen)
{
    xSemaphoreTake(s_dec_mu, portMAX_DELAY);
    s_dec_gen = gen;
    s_bigger = false;
    bool ok = decode_locked(in, len, px, side, got_side);
    bool bigger = s_bigger;
    xSemaphoreGive(s_dec_mu);
    // 23 Dec (alerts didn't play their video, animated drawings stood still): with PSRAM in pieces
    // (largest 296 KB) the player takes 352 px buffers, and every 464 px frame was refused, so the still never
    // moved. Such a frame is shrunk to the buffer's size instead
    if (!ok && bigger) {
        ok = decode_crop(in, len, px, side, side, NULL, NULL);
        if (got_side) *got_side = side;
    }
    return ok;
}
static bool decode(const uint8_t *in, int len, uint16_t *px, int side) { return decode_sz(in, len, px, side, NULL, 0); }
// got_side: also takes a CAM_STILL_PX frame into a bigger buffer (clips saved before 19 Dec)
static bool decode_locked(const uint8_t *in, int len, uint16_t *px, int side, int *got_side)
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
    if (hdr && info.width > side && info.width == info.height) s_bigger = true;   // decode_sz shrinks it
    bool ok = hdr && info.width == side && info.height == side &&
              jpeg_dec_get_outbuf_len(h, &need) == JPEG_ERR_OK && need > 0 &&
              jpeg_dec_get_process_count(h, &count) == JPEG_ERR_OK && count > 0;
    if (ok && need > s_blk_len) {   // once, at the biggest frame's size, in PSRAM (19 Dec: a 464 px
        // clip after a 352 px still needed a bigger block; jpeg_calloc_align put ~22 KB in internal RAM,
        // whose largest free block was ~7 KB, so every clip frame failed and the still never moved)
        if (s_blk) bigbuf_put(s_blk);
        int big = CAM_ALERT_PX * 16 * 3;   // 16 lines of the biggest frame, RGB888
        if (need > big) big = need;
        s_blk = heap_caps_aligned_calloc(16, 1, big, MALLOC_CAP_SPIRAM);
        s_blk_len = s_blk ? big : 0;
        ok = s_blk != NULL;
        if (!ok) ESP_LOGW(TAG, "no %d bytes for the JPEG block", big);
    }
    size_t at = 0, total = (size_t)side * side;
    for (int k = 0; ok && k < count; k++) {
        if (dec_stale()) { ok = false; break; }   // closed mid-frame (~130 ms a frame): its block goes back to the face now
        io.outbuf = s_blk;
        if (jpeg_dec_process(h, &io) != JPEG_ERR_OK) { ok = false; break; }
        int n = io.out_size / 3;   // four pixels a step (camplay_pack565)
        if ((size_t)n > total - at) n = (int)(total - at);
        camplay_pack565(s_blk, px + at, n);
        at += n;
    }
    if (!ok) { jpeg_dec_close(h); s_dec = NULL; }   // a bad frame: a fresh decoder next time
    return ok && at == total;
}

// A drawing (draw.c): the decoder's 8 or 16 full-width rows at a time, each row added into one row of sums at the
// target size (draw_shrink_row), so 1024 px goes to 464 or 352 with only the decoder's block (16 rows) in between
// (the sums' 7 KB only while drawings decode: taken with the block, let go with it by idle_release; 27 Dec memory batch)
#define SHRINK_ACC_N (CAM_ALERT_PX * 4)
static uint32_t *s_shrink_acc;
bool camplay_decode_crop(const uint8_t *in, int len, uint16_t *px, int side, int rows) { return decode_crop(in, len, px, side, rows, NULL, NULL); }
bool camplay_decode_rows(const uint8_t *in, int len, int side, int rows, draw_row_fn put, void *ctx)
{
    uint16_t *line = heap_caps_malloc((size_t)side * 2, MALLOC_CAP_SPIRAM);   // one row at a time (a few hundred bytes)
    bool ok = line && decode_crop(in, len, line, side, rows, put, ctx);
    bigbuf_put(line);
    return ok;
}
static bool decode_crop(const uint8_t *in, int len, uint16_t *px, int side, int rows, draw_row_fn put, void *ctx)
{
    if (!in || !px || len <= 4 || in[0] != 0xFF || in[1] != 0xD8 || side <= 0 || side > CAM_ALERT_PX || rows <= 0 || rows > side) return false;
    xSemaphoreTake(s_dec_mu, portMAX_DELAY);
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB888;
    cfg.block_enable = true;
    s_jpg_used = now_ms();
    bool ok = s_dec || jpeg_dec_open(&cfg, &s_dec) == JPEG_ERR_OK;
    if (!ok) s_dec = NULL;
    jpeg_dec_io_t io = { .inbuf = (uint8_t *)in, .inbuf_len = len };
    jpeg_dec_header_info_t info = { 0 };
    int need = 0, count = 0;
    ok = ok && jpeg_dec_parse_header(s_dec, &io, &info) == JPEG_ERR_OK && info.width >= side && info.height >= side &&
         info.width % 8 == 0 && info.height % 8 == 0 &&
         jpeg_dec_get_outbuf_len(s_dec, &need) == JPEG_ERR_OK && need > 0 &&
         jpeg_dec_get_process_count(s_dec, &count) == JPEG_ERR_OK && count > 0;
    if (ok && need > s_blk_len) {   // 16 rows of 1024 px, RGB888: 48 KB, kept with the decoder (idle_release)
        bigbuf_put(s_blk);
        s_blk = heap_caps_aligned_calloc(16, 1, need, MALLOC_CAP_SPIRAM);
        s_blk_len = s_blk ? need : 0;
        ok = s_blk != NULL;
        if (!ok) ESP_LOGW(TAG, "no %d bytes for the drawing's JPEG block", need);
    }
    if (ok && !s_shrink_acc) {
        s_shrink_acc = heap_caps_malloc(SHRINK_ACC_N * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
        ok = s_shrink_acc != NULL;
        if (!ok) ESP_LOGW(TAG, "no room for the drawing's row sums");
    }
    draw_shrink_t sh = { 0 };
    if (ok) { draw_shrink_init(&sh, info.width, info.height, side, s_shrink_acc, px, side); draw_shrink_crop(&sh, rows);
              if (put) draw_shrink_rows_to(&sh, put, ctx); }
    for (int k = 0; ok && k < count; k++) {
        io.outbuf = s_blk;
        if (jpeg_dec_process(s_dec, &io) != JPEG_ERR_OK) { ok = false; break; }
        for (int r = 0, rows = io.out_size / (info.width * 3); r < rows; r++) draw_shrink_row(&sh, s_blk + (size_t)r * info.width * 3);
    }
    if (!ok && s_dec) { jpeg_dec_close(s_dec); s_dec = NULL; }   // a fresh decoder next time
    ok = ok && draw_shrink_done(&sh);
    xSemaphoreGive(s_dec_mu);
    return ok;
}

bool camplay_decode_scaled(const uint8_t *in, int len, uint16_t *px, int side) { return camplay_decode_crop(in, len, px, side, side); }

bool camplay_decode_still(const uint8_t *jpg, int len, uint16_t *px)
{
    return jpg && px && len > 4 && jpg[0] == 0xFF && jpg[1] == 0xD8 && decode(jpg, len, px, CAM_STILL_PX);
}

bool camplay_decode_still_full(const uint8_t *jpg, int len, uint16_t *px)
{
    if (!px || !camplay_decode_still(jpg, len, px + CAM_STILL_AT)) return false;
    cam_still_into(px, px + CAM_STILL_AT);
    return true;
}

// a minute with no JPEG read or decoded and no clip on: the 128 KB in-buffer, the block and the decoder go
// (made again in a few ms by the next still or clip). Worker only, like everything that uses them.
static volatile bool s_dec_drop;   // the camera player closed: the decoder's tables go at the worker's next pass (28 Dec)
void camplay_cam_closed(void) { s_dec_drop = true; }
static void cam_closed_release(void)   // worker: its ~9 KB of tables (internal when there was room) back now, not a minute later
{
    if (!s_dec_drop && calm_connecting(live_state()) && jpeg_mem_internal()) s_dec_drop = true;   // a call connecting: its RAM first
    if (!s_dec_drop) return;
    lock();
    bool on = s.on;
    unlock();
    if (on) { s_dec_drop = false; return; }   // a clip plays again: it keeps the decoder
    if (xSemaphoreTake(s_dec_mu, 0) != pdTRUE) return;   // a still decoding: next pass
    if (s_dec) { jpeg_dec_close(s_dec); s_dec = NULL; ESP_LOGI(TAG, "camera closed: JPEG decoder released"); }
    s_dec_drop = false;
    xSemaphoreGive(s_dec_mu);
}
static void idle_release(void)
{
    if ((!s_jpg && !s_dec && !s_blk && !s_shrink_acc) || !camplay_idle_release_due(s.on, now_ms() - s_jpg_used)) return;
    if (xSemaphoreTake(s_dec_mu, 0) != pdTRUE) return;   // a still is decoding: next pass
    if (s_dec) { jpeg_dec_close(s_dec); s_dec = NULL; }
    bigbuf_put(s_jpg); s_jpg = NULL;   // (not one of the pool's: freed; NULL is fine)
    bigbuf_put(s_blk); s_blk = NULL; s_blk_len = 0;
    bigbuf_put(s_shrink_acc); s_shrink_acc = NULL;   // (not one of the pool's: freed)
    xSemaphoreGive(s_dec_mu);
    ESP_LOGI(TAG, "a minute idle: JPEG buffers and decoder released");
}

// decode, timed (ms into *ms): the clip time line keeps decoding apart from fetching
static bool decode_ms(const uint8_t *in, int len, uint16_t *px, int side, int *got_side, int *ms, int gen)
{
    int64_t t = now_ms();
    bool ok = decode_sz(in, len, px, side, got_side, gen);
    *ms += (int)(now_ms() - t);
    return ok;
}

// A frame's fetch is over (s_mu not held), whichever task fetched it: on screen, round again, or the still stays
static void frame_done(int k, uint16_t *px, int gen, int i, int got, int want, int fside, bool raw, bool from_card,
                       bool behind, bool still, int64_t t0, int dec, const char *id)
{
    lock();
    s.held = NULL;
    if (gen != s.gen) {   // stopped meanwhile: this buffer is ours to free
        bigbuf_put(px);
        unlock();
        return;
    }
    s.raw = raw;
    bool round = false;
    bool mark = false;   // every frame came in this pass: marked on the card after the lock is let go (below)
    if (got == want) {
        s_retry = 0;
        if (i == 0) ESP_LOGI(TAG, "%s: first frame in %d ms (%s)", id, (int)(now_ms() - t0), raw ? "raw" : from_card ? "card" : "jpeg");
        if (i == 0) { s.pass_t0 = t0; s.pass_ms = 0; }
        int took = (int)(now_ms() - t0);
        s.pass_ms += took;   // fetch + decode, summed: the clip's real fps at its end
        s.t_n++; s.t_fetch += took - dec; s.t_dec += dec;
        s.f_fetch = took - dec; s.f_dec = dec;
        s.f_late = behind || !from_card;
        s.dsc[k].header.w = s.dsc[k].header.h = fside;   // an older clip's 352 px frames in the bigger buffer
        s.dsc[k].header.stride = fside * 2;
        s.dsc[k].data_size = fside * fside * 2;
        s.ready = k;
        s.next = i + 1;
        if (s.n && s.next >= s.n) { s.next = 0; s.passes++; }
        if (s.next == 0) { round = s.worker; s.worker = false; }   // each time round the card is tried first again
        if (still) s.on = false;   // the still: shown and held
        s.due = t0 + s.gap;   // the gap counts from when this frame was asked for: fetching is part of it
    } else if (i > 0) {   // past the last frame: round again
        mark = !raw && s.saved == i;   // every frame came in this pass: the clip's on the card (written after unlock)
        s.saved = 0;
        if (!s.idx) s.n = i;   // (an .idx clip's count is known: one frame that didn't read doesn't shorten it)
        s.next = 0;
        s.passes++;
        round = s.worker;
        s.worker = false;
        int wall = (int)(now_ms() - s.pass_t0);
        ESP_LOGI(TAG, "%s: %d frames in %d ms (%d fps; fetch+decode %d ms a frame)", id, i, wall,
                 wall > 0 ? i * 1000 / wall : 0, s.pass_ms / i);
        perf_note("{\"k\":\"camclip\",\"frames\":%d,\"ms\":%d,\"fps\":%d,\"frame_ms\":%d,\"side\":%d,\"src\":\"%s\"}",
                  i, wall, wall > 0 ? i * 1000 / wall : 0, s.pass_ms / i, (int)s.dsc[0].header.w, raw ? "raw" : "card/jpeg");   // GET /api/perf
        s.due = now_ms();
    } else {   // no frames at all (an event without a clip, or no room for its JPEG): the still stays
        ESP_LOGW(TAG, "%s: no frames (%d bytes)", id, got);
        mem_map("no first frame");
        use_log("camera clip: no first frame, the still stays (%s, PSRAM largest %u KB)", s_jpg ? "none came" : "no room for its JPEG",
                (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        s.on = false;
    }
    unlock();
    // no card work under s_mu:
    // the file, then the note of it
    if (mark && card_frames(id, NULL) < 0) {
        card_done(id, i);
        lock();
        remember(id);
        unlock();
    }
    if (round) poke_player();   // the worker's pass is over: the player reads the card again
    // shown now, not at the main loop's next look (~100 ms), so the other buffer is free for the next frame at once.
    // Another size than the last waits for that look: cam_alert_tick scales it in the same round
    if (got == want && fside == CAM_ALERT_PX) camplay_tick();
}

// The watch worker's frames: the still, raw ones, and a pass the card can't give (from the Mac)
void camplay_fetch(void)
{
    idle_release();
    cam_closed_release();   // the camera closed: the decoder now (a still reopens it in a few ms)
    if (talk_busy()) {   // an ask has the Wi-Fi: the picture holds still
        if (!talk_hushed()) return;
        lock();
        char on[24];
        snprintf(on, sizeof(on), "%s", s.id);
        unlock();
        if (!camplay_cached(on)) return;   // (Puffs quieted for this video, its words still coming: from the SD card it plays)
    }
    lock();
    int k = s.front < 0 || !s.px[1] ? 0 : 1 - s.front;   // one buffer (PSRAM tight): always 0
    bool mine = s.worker || s.raw || s.still || !s_player;   // else the player has it (card frames)
    if (!mine || !s.on || s.held || s.ready >= 0 || now_ms() < s.due || !s.px[k]) { unlock(); return; }
    if (s_have > 0 && !strcmp(s.id, s_coming) && s.next >= s_have) { unlock(); return; }   // still downloading: after the next one
    uint16_t *px = s.held = s.px[k];
    int gen = s.gen, i = s.next, side = s.side;
    bool raw = s.raw;
    bool behind = s_have > 0 && !strcmp(s.id, s_coming);   // its clip is still coming onto the card
    char id[24];
    snprintf(id, sizeof(id), "%s", s.id);
    unlock();
    int64_t t0 = now_ms();
    int want = side * side * 2, got = -1, fside = side, dec = 0;
    char path[80];
    bool from_card = false;
    bool still = s.still;
    if (still && jpg_buf()) {   // the alert's one sharp picture (18 Dec)
        snprintf(path, sizeof(path), "/camera/frame?id=%s&f=still", id);
        int n = watch_request(path, false, (char *)s_jpg, JPG_MAX, 4000);
        if (n > 4 && decode_ms(s_jpg, n, px, side, NULL, &dec, 0)) got = want;
        raw = false;
    } else if (!raw && jpg_buf()) {
        int n = card_read(id, i);   // the SD card first: no wait on the Mac
        if (n > 4 && decode_ms(s_jpg, n, px, side, &fside, &dec, 0)) {
            got = want; from_card = true;
            lock();
            if (gen == s.gen && s.saved == i) s.saved = i + 1;
            unlock();
        }
        else if (n == 0 && i > 0 && card_frames(id, NULL) == i) got = -1;   // past the clip's end
        else if (camplay_gallery_clip(id)) got = -1;   // a drawing's frames are only ever on the card: the still stays
        else {
            snprintf(path, sizeof(path), "/camera/frame?id=%s&i=%d&f=jpg", id, i);
            int st = 0;
            n = watch_request_st(path, (char *)s_jpg, JPG_MAX, 4000, &st);
            if (n > 4 && s_jpg[0] == 0xFF && s_jpg[1] == 0xD8 && decode_ms(s_jpg, n, px, side, &fside, &dec, 0)) {
                got = want;
                if (side == CAM_ALERT_PX && card_write(id, i, s_jpg, n)) {
                    lock();
                    if (gen == s.gen && s.saved == i) s.saved = i + 1;
                    unlock();
                }
            } else if (st != 404 && s_retry < 5) {   // no answer, or a frame that wouldn't decode: the same
                // frame again shortly, never "the clip ended" (19 Dec: one hiccup made a 1-frame clip)
                s_retry++;
                ESP_LOGW(TAG, "%s: frame %d didn't come (status %d, %d bytes): try %d", id, i, st, n, s_retry);
                perf_note("{\"k\":\"camframe_retry\",\"frame\":%d,\"status\":%d,\"bytes\":%d}", i, st, n);
                lock();
                s.held = NULL;
                bool stale = gen != s.gen;
                if (!stale) s.due = now_ms() + 300;
                unlock();
                if (stale) bigbuf_put(px);   // stopped meanwhile: this buffer is ours to free
                return;
            } else if (i == 0 && st == 404) raw = true;   // no JPEGs for this one (or an older bridge): raw frames
        }
    }
    if (raw) {
        if (side == THUMB_PX) snprintf(path, sizeof(path), "/camera/frame?id=%s&s=thumb&i=%d", id, i);
        else snprintf(path, sizeof(path), "/camera/frame?id=%s&i=%d", id, i);
        got = watch_request(path, false, (char *)px, want + 1, 4000);
    }
    frame_done(k, px, gen, i, got, want, fside, raw, from_card, behind, still, t0, dec, id);
}

// The player's own JPEG buffer (the worker may be downloading the same clip into s_jpg meanwhile), sized to the
// clip's frames and gone when the clip is (player task only)
static uint8_t *s_pj;
static int s_pj_cap;
// frame i of id from the card into s_pj: its length; 0 if the card doesn't have it; -1 no room for it
static int file_read(const char *id, int i, uint8_t **buf, int *cap_io)
{
    if (!storage_ready() || !cam_alert_id_ok(id)) return 0;
    char p[96];
    frame_path(p, sizeof(p), id, i);
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    struct stat st;
    int len = fstat(fileno(f), &st) == 0 ? (int)st.st_size : JPG_MAX;
    if (len > *cap_io) {
        int cap = camplay_jpg_cap(len, JPG_MAX);
        bigbuf_put(*buf);
        *buf = cap ? heap_caps_malloc(cap, MALLOC_CAP_SPIRAM) : NULL;
        *cap_io = *buf ? cap : 0;
    }
    int n = *buf ? (int)fread(*buf, 1, *cap_io, f) : -1;
    fclose(f);
    return n;
}
// Read ahead (24 Dec, after-christmas speed): frame i+1 comes off the card while frame i decodes. Real use 21-23 Dec:
// each clip frame was its card read (50-60 ms) then its decode (~105 ms), one after the other: 6.1 fps at best. The
// read is mostly the card's own wait, so a reader beside the player (core 0) overlaps it with the decode
static struct { char id[24]; int i, n, cap; uint8_t *buf; int st; bool busy; } s_pf;   // st 0 idle, 1 asked, 2 ready; busy: reading (lock())
static TaskHandle_t s_pf_th;
static void pf_task(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        lock();
        if (s_pf.st != 1) { unlock(); continue; }
        char id[24];
        snprintf(id, sizeof(id), "%s", s_pf.id);
        int i = s_pf.i, cap = s_pf.cap;
        uint8_t *b = s_pf.buf;
        s_pf.buf = NULL;   // being read into
        s_pf.busy = true;
        unlock();
        int n = file_read(id, i, &b, &cap);
        lock();
        s_pf.busy = false;
        s_pf.buf = b;
        s_pf.cap = cap;
        s_pf.n = n;
        bool same = s_pf.st == 1 && s_pf.i == i && !strcmp(s_pf.id, id);
        s_pf.st = same ? 2 : 0;
        unlock();
        if (s_player) xTaskNotifyGive(s_player);
    }
}
static void pf_ask(const char *id, int i)
{
    if (!s_pf_th && xTaskCreatePinnedToCoreWithCaps(pf_task, "camread", 4096, NULL, 2, &s_pf_th, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_pf_th = NULL;   // no reader: each frame read in turn, as before
        return;
    }
    lock();
    bool idle = !s_pf.busy;   // (one being read: this ask waits for the next frame)
    if (idle) { snprintf(s_pf.id, sizeof(s_pf.id), "%s", id); s_pf.i = i; s_pf.st = 1; }
    unlock();
    if (idle) xTaskNotifyGive(s_pf_th);
}
// frame i of id from the card into s_pj: its length; 0 if the card doesn't have it; -1 no room for it
#define PF_STUCK_MS 2000
static int player_read(const char *id, int i, int gen)
{
    int n = 0;
    bool got = false;
    lock();
    bool asked = s_pf.st != 0 && s_pf.i == i && !strcmp(s_pf.id, id);
    unlock();
    static camplay_ahead_t ahead;   // (the player task only)
    static int ahead_gen;
    if (ahead_gen != gen) { ahead_gen = gen; ahead = (camplay_ahead_t){ 0 }; }
    // Being read already: that read is waited for, never done a second time (29 Dec: given up on at 300 ms, then the same
    // frame read again here). PF_STUCK_MS is only for a card that hangs; a clip that closed isn't waited for
    int64_t t0 = now_ms();
    while (asked && now_ms() - t0 < PF_STUCK_MS && gen == *(volatile int *)&s.gen) {
        int waited = (int)(now_ms() - t0);
        lock();
        int st = s_pf.st;
        if (st == 2) {
            uint8_t *b = s_pj; int c = s_pj_cap;
            s_pj = s_pf.buf; s_pj_cap = s_pf.cap;
            s_pf.buf = b; s_pf.cap = c;
            n = s_pf.n;
            s_pf.st = 0;
            got = n > 4;   // not there yet when it was read (its clip still coming): read again now
        } else if (st == 1 && !s_pf.busy && waited >= 5) {
            s_pf.st = st = 0;   // the reader hasn't started it (core 0 busy): read it here, as before
        }
        unlock();
        if (st != 1) break;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5));
    }
    if (got) { s_pf_hits++; camplay_ahead_was(&ahead, (int)(now_ms() - t0)); }
    else n = file_read(id, i, &s_pj, &s_pj_cap);
    if (n > 4 && camplay_ahead_ask(&ahead)) pf_ask(id, i + 1);
    return n;
}
static void pf_free(void)   // the clip is over: the reader's buffer goes too (one being read keeps its own)
{
    lock();
    if (!s_pf.busy) { bigbuf_put(s_pf.buf); s_pf.buf = NULL; s_pf.cap = 0; s_pf.st = 0; }
    unlock();
}

// A drawing's frame kept a byte a pixel (29 Dec): off the card through its palette into the picture. No JPEG buffer, no
// decoder and its internal tables, no reader beside it: a frame's card time and its look-up fit its 200 ms
static bool clip_stale(void *gen) { return (int)(intptr_t)gen != *(volatile int *)&s.gen; }
static bool idx_frame(const char *id, int i, uint16_t *px, int side, int gen, int *dec_ms)
{
    if (!storage_ready() || !cam_alert_id_ok(id)) return false;
    char p[96], leaf[12];
    snprintf(leaf, sizeof(leaf), "%02d.idx", i);
    clip_path(p, sizeof(p), id, leaf);
    int rd = 0, dr = 0;
    bool ok = clip8_read(p, px, side, clip_stale, (void *)(intptr_t)gen, &rd, &dr);
    *dec_ms += dr / 1000;
    return ok;
}

// One step of the player: a frame off the card onto the screen. Returns what camplay_next_step says to wait
static int player_step(void)
{
    char id[24];
    lock();
    snprintf(id, sizeof(id), "%s", s.id);
    bool on = s.on, mine = !s.worker && !s.raw && !s.still;
    unlock();
    if (!on) { bigbuf_put(s_pj); s_pj = NULL; s_pj_cap = 0; pf_free(); clip8_read_free(); }
    if (!on || !mine) return CAMPLAY_STEP_SLEEP;
    // an ask has the Wi-Fi: the picture holds still, unless Puffs was quieted for this video and it's on the card
    bool talk = talk_busy() && !(talk_hushed() && camplay_cached(id));
    if (talk) clip8_read_free();   // (held still: its card buffer is the talk's)
    lock();
    int k = s.front < 0 || !s.px[1] ? 0 : 1 - s.front;   // one buffer (PSRAM tight): always 0
    bool behind = s_have > 0 && !strcmp(s.id, s_coming);   // its clip is still coming onto the card
    int wait = camplay_next_step(s.on, s.worker || s.raw || s.still, s.held != NULL, s.ready >= 0, talk,
                                 behind && s.next >= s_have, s.due - now_ms());
    if (wait == 0 && !s.px[k]) wait = CAMPLAY_STEP_SLEEP;
    if (wait != 0) { unlock(); return wait; }
    uint16_t *px = s.held = s.px[k];
    int gen = s.gen, i = s.next, side = s.side;
    bool idx = s.idx;
    snprintf(id, sizeof(id), "%s", s.id);
    unlock();
    int64_t t0 = now_ms();
    int want = side * side * 2, got = -1, fside = side, dec = 0;
    int n = idx ? 0 : player_read(id, i, gen);
    if (idx) {
        if (idx_frame(id, i, px, side, gen, &dec)) got = want;   // (not read: i > 0 goes round again, 0 leaves the still)
    } else if (n > 4 && decode_ms(s_pj, n, px, side, &fside, &dec, gen)) {
        got = want;
        lock();
        if (gen == s.gen && s.saved == i) s.saved = i + 1;
        unlock();
    } else if (!(n == 0 && i > 0 && card_frames(id, NULL) == i) && !camplay_gallery_clip(id)) {   // not past the clip's end: not on the card
        // (or no room for its JPEG): this pass goes to the watch worker, which asks the Mac, as before
        lock();
        s.held = NULL;
        bool stale = gen != s.gen;
        if (!stale) s.worker = true;
        unlock();
        if (stale) bigbuf_put(px);
        else {
            ESP_LOGI(TAG, "%s: frame %d not on the card (%d bytes): the worker has this pass", id, i, n);
            if (n < 0) use_log("camera clip: no room for the player's JPEG (PSRAM largest %u KB): the worker tries",
                               (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
            if (s_wake) s_wake();
        }
        return CAMPLAY_STEP_SLEEP;
    }
    frame_done(k, px, gen, i, got, want, fside, false, true, behind, false, t0, dec, id);
    return 0;
}

static void player_task(void *arg)
{
    for (;;) {
        int ms = player_step();
        if (ms == 0) continue;   // the next frame's already due: no nap (the worker's 10 ms one cost ~7% a frame)
        TickType_t t = ms < 0 ? portMAX_DELAY : pdMS_TO_TICKS(ms);
        ulTaskNotifyTake(pdTRUE, t ? t : 1);
    }
}

void camplay_tick(void)
{
    lock();
    bool any = s.ready >= 0;
    unlock();
    if (!any) return;
    int64_t t = now_ms();
    bsp_display_lock(-1);   // only to swap the picture: LVGL draws it after, unlocked from here
    lock();
    int k = s.ready;
    s.ready = -1;
    unlock();
    if (k >= 0 && s.img) {
        s.t_lock += (int)(now_ms() - t);   // waited while LVGL drew the last frame (or anything else)
        s.front = k;
        const int64_t was = s.last_at;
        s.last_at = now_ms();
        if (s.shown && s.last_at - was > s.stood) {
            s.stood = (int)(s.last_at - was);
            s.stood_why = s.f_late ? "the network (its frames were still coming)" : s.f_fetch + s.f_dec < s.stood / 2 ? "held (a talk, or the screen)" : s.f_dec > s.f_fetch ? "the decoder" : "the card";
        }
        if (!s.shown++) s.first_at = s.last_at;
        if (s.passes && ++s.re_n == 2) s.re_at = s.last_at;   // (its first is still the last one of the slow round)
        lv_image_cache_drop(&s.dsc[k]);   // same picture, new pixels
        lv_image_set_src(s.img, &s.dsc[k]);
        lv_obj_invalidate(s.img);
        if (s.fill) {   // the bar: frames shown out of the clip's (10 until its end is known)
            lock();
            int n = s.n ? s.n : 25, at = s.next ? s.next : n;
            unlock();
            lv_obj_set_width(s.fill, lv_obj_get_width(s.track) * (at > n ? n : at) / n);
        }
        if (s.ring) {   // the rim: how far through the clip (19 Dec)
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

// An animated drawing's badge (the approved mockup: a purple circle with a play mark), d px, bottom right of parent
lv_obj_t *camplay_anim_badge(lv_obj_t *parent, int d, int inset)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(b, d, d);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(CAMPLAY_ANIM_BADGE_RGB), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_align(b, LV_ALIGN_BOTTOM_RIGHT, -inset, -inset);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, LV_SYMBOL_PLAY);
    lv_obj_set_style_text_font(l, d >= 40 ? &lv_font_montserrat_20 : &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_align(l, LV_ALIGN_CENTER, d / 16, 0);   // (the triangle's weight sits left of its box)
    return b;
}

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

// The replay button (18 Dec):
// an invisible hit box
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
