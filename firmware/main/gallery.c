// gallery.c: the Gallery app (gallery.h). Files on the SD card, a worker task for every read and decode, LVGL
// only binds what's ready. Pixels are held for the tiles in view and one row more each way (gallery_window), and
// for the one drawing open full screen; all of it goes when the app closes.
#include "ui_gone.h"
#include "mem_note.h"
#include "gallery.h"
#include "gallery_logic.h"
#include "gallery_talk.h"
#include "pal_fast_logic.h"   // pal_fast_blit: a scaled picture drawn by rows while it moves
#include "ui_drain.h"
#include "home_mic.h"   // the shared glass mic sits over an open drawing
#include "voicechat.h"   // voicechat_bar_home: the talking bar is up over the drawing
#include "nav.h"   // nav_chat_open
#include "live.h"   // live_busy: a call keeps its memory
#include "draw.h"   // draw_busy: so does a drawing on its way
#include "talk.h"
#include "call_mem.h"
#include "camplay.h"
#include "home_drawing.h"
#include "home_drawing_logic.h"   // hd_id: which drawing home is
#include "gallery_menu.h"
#include "press_force.h"   // THE push
#include "avatar.h"   // avatar_rest_stage
#include "draw_anim.h"   // DRAW_ANIM_GIF
#include "cam_alert_logic.h"   // CAM_ALERT_PX: an animated drawing's frames
#include "storage.h"
#include "ui_press.h"
#include "use_log.h"
#include "wallclock.h"
#include "ui_status.h"
#include "ui_motion_curve.h"
#include "ui_drag.h"
#include "ui_meas.h"   // the tear meter's lines (27 Dec)
#include "ui_pager.h"
#include "ui_grow.h"
#include "ui_carousel.h"
#include "sprites.h"
#include "arena.h"   // arena_lend: the face's frame blocks lent while an app covers home (logged)
#include "watch.h"   // watch_warm_free: Alerts' made-ahead picture gives way to a drawing
#include "psram_top.h"   // psram_malloc_if_room: no failed asks when PSRAM is short (27 Dec)
#include "iram_logic.h"   // iram_room: the card buffer only with the floor left over
#include "ui_slide.h"   // UI_SLIDE_ONE_KB: the opening's picture keeps its room
#include "bigbuf.h"   // the two frame blocks (26 Dec): the grow, the open picture, the player's pair
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "cJSON.h"
#include "bsp/esp-bsp.h"
#include "misc/cache/instance/lv_image_cache.h"
#include "src/core/lv_obj_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"

LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_regular_22);
LV_FONT_DECLARE(inter_semibold_16);

static const char *TAG = "gallery";
#define GDIR      STORAGE_ROOT "/puffs/gallery"
#define ROOT_OF   STORAGE_ROOT "/puffs/%s"      // gallery_folder(id)
#define DRAWDIR   STORAGE_ROOT "/puffs/draw"
#define TOPF      GDIR "/.top"          // the highest number ever used, so a deleted drawing's is never another's
#define IMPORTED  GDIR "/.imported"     // the drawings from before the app came in once
#define JPEG_MAX  (900 * 1024)          // (draw.c's DRAW_RAM_MAX is about this)
#define PILL_MS   2000

typedef struct { uint32_t id; int64_t at; char name[48]; bool anim; } gitem_t;   // anim: its frames in a<id>/ (draw_anim.h)
static EXT_RAM_BSS_ATTR gitem_t s_items[GALLERY_MAX + 2];   // newest first (+2: the talk practice's own, while it runs)
static bool s_sample;                   // it runs: the Gallery shows its two drawings and none of the real ones
static int s_n;
static bool s_indexed;
static uint32_t s_next_id = 1;
static SemaphoreHandle_t s_mu;          // s_items, s_n, s_next_id, the worker's asks

// LVGL's side (display lock)
#define CAP_TEXT_W 248   // the caption's words: with its padding it stays inside the round glass at its height
#define CAP_PAD_X  18
#define CAP_PAD_Y  10
#define CAP_BOTTOM 162   // its bottom this far above the screen's: over the glass mic (29 Dec; its top is at y 312), clear of it
static lv_obj_t *s_panel, *s_grid, *s_title, *s_foot, *s_empty, *s_view, *s_vimg, *s_dots, *s_pill, *s_plabel, *s_ptime;
static EXT_RAM_BSS_ATTR lv_obj_t *s_tile[GALLERY_MAX];
static EXT_RAM_BSS_ATTR uint16_t *s_thumb[GALLERY_MAX];
static EXT_RAM_BSS_ATTR lv_image_dsc_t s_tdsc[GALLERY_MAX];
static EXT_RAM_BSS_ATTR uint32_t s_tile_id[GALLERY_MAX];
static int s_tiles;                     // tiles made (== s_n at the time)
static uint16_t *s_full;                // the open drawing's pixels
static lv_image_dsc_t s_fdsc;
static uint32_t s_full_id;              // whose pixels s_full holds
// Its neighbours, decoded full size once it has landed (23 Dec: swiping was jerky:
// 4-6 fps, each side a thumbnail scaled 3x every frame). [0] newer (left), [1] older (right): a swipe
// moves three 1:1 pictures and nothing is decoded or scaled while it moves; landing takes the one ready (no blur).
static uint16_t *s_nb[2];
static lv_image_dsc_t s_nbdsc[2];
static uint32_t s_nb_id[2];
static bool s_pal_lent;                 // the pal's frames lent while a drawing is full screen (room for the three)
static int s_cur = -1;                  // the open drawing (an index into the tiles), -1: the grid
static int64_t s_open_us;               // a tap's time, for "full screen in N ms"

// the worker's asks (s_mu)
static volatile bool s_on;              // the app is up
static int s_w0 = 0, s_w1 = -1;         // the tiles wanted
static uint32_t s_want_full;            // an id to decode full screen, 0: none
static uint32_t s_want_card;            // ... for the push's card, once it's up over a thumbnail
static uint32_t s_kill[4];              // deleted for good: their files go
static int s_kills;
static TaskHandle_t s_task;

static void lock(void) { if (!s_mu) s_mu = xSemaphoreCreateMutex(); xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }
static void path(char *p, size_t n, uint32_t id, const char *ext) { snprintf(p, n, ROOT_OF "/%08u%s", gallery_folder(id), (unsigned)id, ext); }

// ---------------------------------------------------------------- files (any task but LVGL's)
#define READ_NO_ROOM (-2)   // read_all's *n when the file is there but PSRAM had no piece for it
static uint8_t *read_all(const char *p, int *n, int max)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    long len = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    // only with room for it (27 Dec: 18 failed asks, the last 47 KB, and "no file" said for no room)
    uint8_t *b = len > 0 && len <= max && fseek(f, 0, SEEK_SET) == 0 ? psram_malloc_if_room(len, PSRAM_ROOM_SPARE) : NULL;
    if (!b && len > 0 && len <= max) *n = READ_NO_ROOM;
    if (b && fread(b, 1, len, f) != (size_t)len) { heap_caps_free(b); b = NULL; }
    fclose(f);
    if (b) *n = (int)len;
    return b;
}
static bool write_all(const char *p, const void *b, size_t n)
{
    char tmp[80];
    snprintf(tmp, sizeof(tmp), "%s.part", p);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(b, 1, n, f) == n;
    ok = fclose(f) == 0 && ok;
    if (ok) { unlink(p); ok = rename(tmp, p) == 0; }
    if (!ok) unlink(tmp);
    return ok;
}
static uint16_t *thumb_make(const uint8_t *jpg, int n)   // 155 px, decoded once (16-byte aligned for the decoder)
{
    uint16_t *px = heap_caps_aligned_alloc(16, GALLERY_THUMB_BYTES, MALLOC_CAP_SPIRAM);
    if (px && !camplay_decode_scaled(jpg, n, px, GALLERY_TILE)) { heap_caps_free(px); px = NULL; }
    return px;
}
// A saved thumbnail, 48 KB, in 6 card commands. Through stdio it came 128 bytes at a time, and straight into PSRAM the SD
// driver fetches one sector a command (sprites.c): ~94 commands a tile, so a flick outran them (29 Dec, on Puffs: 4-6
// empty tiles a stroke for 222-506 ms). s_cbuf is the worker's alone, held only while thumbnails are being read and
// never in a call or with a drawing open; without room for it: straight in, as whole a read as the driver makes
#define CARD_BUF 8192
static uint8_t *s_cbuf;
static int s_reads, s_read_us;          // thumbnails read since the last scroll's line, and their time in all
static void card_buf_free(void) { heap_caps_free(s_cbuf); s_cbuf = NULL; }
static void card_buf_get(void)
{
    if (!s_cbuf && iram_room(heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                             CARD_BUF, IRAM_BOUNCE_FLOOR))
        s_cbuf = heap_caps_malloc(CARD_BUF, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
}
static uint16_t *thumb_read(const char *p)
{
    int fd = open(p, O_RDONLY);
    if (fd < 0) return NULL;
    int64_t t0 = esp_timer_get_time();
    uint8_t *b = psram_malloc_if_room(GALLERY_THUMB_BYTES, PSRAM_ROOM_SPARE);
    size_t got = 0;
    while (b && got < GALLERY_THUMB_BYTES) {
        size_t n = GALLERY_THUMB_BYTES - got;
        if (s_cbuf && n > CARD_BUF) n = CARD_BUF;
        ssize_t k = read(fd, s_cbuf ? s_cbuf : b + got, n);
        if (k <= 0) break;
        if (s_cbuf) memcpy(b + got, s_cbuf, k);
        got += k;
    }
    close(fd);
    if (b && got != GALLERY_THUMB_BYTES) { heap_caps_free(b); b = NULL; }
    if (b) { s_reads++; s_read_us += (int)(esp_timer_get_time() - t0); }
    return (uint16_t *)b;
}
// a tile's thumbnail: its .thm, else made now from its JPEG and saved (once: the drawings from before the app)
static uint16_t *thumb_get(uint32_t id)
{
    char p[64];
    path(p, sizeof(p), id, ".thm");
    int n = 0;
    uint16_t *px = thumb_read(p);
    if (px) return px;
    card_buf_free();   // (a decode is next: its tables want internal RAM)
    path(p, sizeof(p), id, ".jpg");
    uint8_t *jpg = read_all(p, &n, JPEG_MAX);
    if (!jpg) return NULL;
    int64_t t0 = esp_timer_get_time();
    px = thumb_make(jpg, n);
    heap_caps_free(jpg);
    if (px) {
        path(p, sizeof(p), id, ".thm");
        write_all(p, px, GALLERY_THUMB_BYTES);
        use_log("gallery: thumbnail %u made once (%d ms)", (unsigned)id, (int)((esp_timer_get_time() - t0) / 1000));
    }
    return px;
}
static void meta_write(uint32_t id, const char *name, int64_t at)
{
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "name", name && *name ? name : "Drawing");
    cJSON_AddNumberToObject(j, "at", (double)at);
    char *s = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    char p[64];
    path(p, sizeof(p), id, ".json");
    if (s) write_all(p, s, strlen(s));
    free(s);
}
static void meta_read(uint32_t id, gitem_t *it)
{
    char p[64];
    path(p, sizeof(p), id, ".json");
    int n = 0;
    uint8_t *b = read_all(p, &n, 2048);
    it->id = id;
    it->at = 0;
    strlcpy(it->name, "Drawing", sizeof(it->name));
    char d[64];
    struct stat st;
    snprintf(d, sizeof(d), GDIR "/a%08u/done", (unsigned)id);
    it->anim = stat(d, &st) == 0;   // an animated drawing: its frames are whole beside it
    if (!b) return;
    cJSON *j = cJSON_ParseWithLength((const char *)b, n);
    heap_caps_free(b);
    const cJSON *nm = cJSON_GetObjectItem(j, "name"), *at = cJSON_GetObjectItem(j, "at");
    if (cJSON_IsString(nm) && nm->valuestring[0]) strlcpy(it->name, nm->valuestring, sizeof(it->name));
    if (cJSON_IsNumber(at)) it->at = (int64_t)at->valuedouble;
    cJSON_Delete(j);
}
static int by_newest(const void *a, const void *b)
{
    const gitem_t *x = a, *y = b;
    return x->id < y->id ? 1 : x->id > y->id ? -1 : 0;
}
// the drawings from before the app (/puffs/draw/<n>.jpg, the last 16), oldest first, once
static void import_old(void)
{
    struct stat st;
    if (stat(IMPORTED, &st) == 0) return;
    DIR *d = opendir(DRAWDIR);
    struct { char name[32]; time_t at; } old[24];
    int k = 0;
    struct dirent *e;
    while (d && (e = readdir(d)) && k < 24) {
        size_t l = strlen(e->d_name);
        if (l < 5 || l > 20 || strcmp(e->d_name + l - 4, ".jpg")) continue;
        char p[64];
        snprintf(p, sizeof(p), DRAWDIR "/%.20s", e->d_name);
        if (stat(p, &st) != 0 || st.st_size < 1000) continue;
        strlcpy(old[k].name, e->d_name, sizeof(old[k].name));
        old[k].at = st.st_mtime;
        k++;
    }
    if (d) closedir(d);
    for (int i = 1; i < k; i++)   // oldest first, so the newest gets the highest number
        for (int j = i; j > 0 && old[j].at < old[j - 1].at; j--) { typeof(old[0]) t = old[j]; old[j] = old[j - 1]; old[j - 1] = t; }
    int got = 0;
    for (int i = 0; i < k; i++) {
        char from[64], to[64];
        snprintf(from, sizeof(from), DRAWDIR "/%.20s", old[i].name);
        int n = 0;
        uint8_t *jpg = read_all(from, &n, JPEG_MAX);
        if (!jpg) continue;
        lock();
        uint32_t id = s_next_id++;
        unlock();
        path(to, sizeof(to), id, ".jpg");
        if (write_all(to, jpg, n)) { meta_write(id, "Drawing", old[i].at > 1700000000 ? (int64_t)old[i].at : 0); got++; }
        heap_caps_free(jpg);
    }
    FILE *f = fopen(IMPORTED, "wb");
    if (f) fclose(f);
    use_log("gallery: %d earlier drawings brought in", got);
}
static void sample_files_gone(void)
{
    static const char *const EXT[] = { ".jpg", ".thm", ".json" };
    char p[64];
    for (uint32_t id = GALLERY_SAMPLE_MOVING; id <= GALLERY_SAMPLE_STILL; id++)
        for (int i = 0; i < 3; i++) { path(p, sizeof(p), id, EXT[i]); unlink(p); }
    snprintf(p, sizeof(p), ROOT_OF "/a%08u", gallery_folder(GALLERY_SAMPLE_MOVING), (unsigned)GALLERY_SAMPLE_MOVING);
    struct stat st;
    if (stat(p, &st) == 0) draw_anim_remove(p);
}
// ---- a deleted drawing's files (the worker). Its number stays used: Messages, home and the Mac may still know a drawing by it
static uint32_t top_kept(void)
{
    char b[12] = "";
    FILE *f = fopen(TOPF, "rb");
    if (!f) return 0;
    size_t n = fread(b, 1, sizeof(b) - 1, f);
    fclose(f);
    b[n] = 0;
    return gallery_top_read(b);
}
static bool top_keep(void)
{
    lock();
    uint32_t top = s_next_id - 1;
    unlock();
    if (top_kept() >= top) return true;
    char b[12];
    snprintf(b, sizeof(b), "%08u", (unsigned)top);
    return write_all(TOPF, b, 8);
}
static void leftovers_gone(uint32_t id)   // all but its JPEG
{
    char p[64];
    struct stat st;
    path(p, sizeof(p), id, ".thm");
    unlink(p);
    path(p, sizeof(p), id, ".crd");
    unlink(p);
    path(p, sizeof(p), id, ".json");
    unlink(p);
    snprintf(p, sizeof(p), ROOT_OF "/a%08u", gallery_folder(id), (unsigned)id);
    if (stat(p, &st) == 0) draw_anim_remove(p);
}
static bool files_gone(uint32_t id)   // the JPEG first: without it the rest is nobody's (sweep), never a drawing half there
{
    char p[64];
    struct stat st;
    if (!gallery_sample_id(id) && !top_keep()) return false;
    path(p, sizeof(p), id, ".jpg");
    if (unlink(p) != 0 && stat(p, &st) == 0) return false;
    leftovers_gone(id);
    home_drawing_forget(id);
    return true;
}
static void sweep(void)   // what a delete cut short left: files whose JPEG isn't there (asked for each, not read off a list)
{
    uint32_t id[16];
    int n = 0;
    DIR *d = opendir(GDIR);
    struct dirent *e;
    while (d && n < 16 && (e = readdir(d))) {
        long v = gallery_left_of(e->d_name);
        bool have = v < 0;
        for (int i = 0; i < n && !have; i++) have = id[i] == (uint32_t)v;
        if (have) continue;
        char p[64];
        struct stat st;
        path(p, sizeof(p), (uint32_t)v, ".jpg");
        errno = 0;
        if (stat(p, &st) != 0 && errno == ENOENT) id[n++] = (uint32_t)v;
    }
    if (d) closedir(d);
    for (int i = 0; i < n; i++) leftovers_gone(id[i]);
    if (n) use_log("gallery: swept what %d deleted drawings left", n);
}
static void kills(void)
{
    for (;;) {
        lock();
        uint32_t id = s_kills ? s_kill[0] : 0;
        if (id) memmove(s_kill, s_kill + 1, --s_kills * sizeof(s_kill[0]));
        unlock();
        if (!id) return;
        int64_t t0 = esp_timer_get_time();
        bool ok = files_gone(id);
        if (!ok) { lock(); s_indexed = false; unlock(); }   // still on the card: listed again next time
        use_log("gallery: drawing %u %s (%d ms)", (unsigned)id, ok ? "deleted" : "NOT deleted: the card refused", (int)((esp_timer_get_time() - t0) / 1000));
    }
}
static void build_index(void)
{
    if (!storage_ready()) return;
    mkdir(STORAGE_ROOT "/puffs", 0775);
    mkdir(GDIR, 0775);
    sample_files_gone();   // (a practice a restart cut short)
    uint32_t top = 0;
    DIR *d = opendir(GDIR);
    struct dirent *e;
    while (d && (e = readdir(d))) { long v = gallery_id_of(e->d_name, ".jpg"); if (v > (long)top) top = (uint32_t)v; }
    if (d) closedir(d);
    if (top_kept() > top) top = top_kept();   // the newest may have been deleted
    lock();
    if (s_next_id <= top) s_next_id = top + 1;
    unlock();
    import_old();
    sweep();
    // the list's scratch (~34 KB) only while it's made (27 Dec memory batch: it sat in PSRAM's BSS all day); none: not
    // listed this time, tried again at the next ask (the numbers above go on from the card's either way)
    gitem_t *tmp = heap_caps_calloc(GALLERY_MAX * 2, sizeof(gitem_t), MALLOC_CAP_SPIRAM);
    if (!tmp) { use_log("gallery: no room to list the drawings now"); return; }
    int n = 0;
    d = opendir(GDIR);
    while (d && (e = readdir(d)) && n < GALLERY_MAX * 2) { long v = gallery_id_of(e->d_name, ".jpg"); if (v > 0) tmp[n++].id = (uint32_t)v; }
    if (d) closedir(d);
    qsort(tmp, n, sizeof(tmp[0]), by_newest);
    if (n > GALLERY_MAX) n = GALLERY_MAX;
    for (int i = 0; i < n; i++) meta_read(tmp[i].id, &tmp[i]);
    lock();
    memcpy(s_items, tmp, n * sizeof(tmp[0]));
    s_n = n;
    s_indexed = true;
    unlock();
    heap_caps_free(tmp);
}

// ---- pictures by email: which one "this" is, and its file (the Mac asks, sync.c)
static uint32_t s_seen_id;              // the last drawing full screen (s_mu)
static bool s_seen_open;
static int64_t s_seen_us;
static uint32_t s_seen_call;            // the drawing the call began over: "this" till the call ends, however long it takes
static int64_t s_seen_call_us;          // when it was last begun over, or made (GALLERY_TALK_ON_S)
static void seen_set(uint32_t id, bool open)
{
    if (!id) return;
    lock();
    if (open || id == s_seen_id) { s_seen_id = id; s_seen_open = open; s_seen_us = esp_timer_get_time(); }
    unlock();
}
void gallery_seen(uint32_t id, bool open)   // from outside: another drawing came up (a new one, in Messages), that's "this" now
{
    lock();
    if (id && s_seen_call && id != s_seen_call) s_seen_call = id;   // (in a talk about a drawing: held as that one was)
    unlock();
    seen_set(id, open);
}
void gallery_thumb_path(uint32_t id, char *p, size_t n) { path(p, n, id, ".thm"); }
void gallery_card_path(uint32_t id, char *p, size_t n) { path(p, n, id, ".crd"); }
uint32_t gallery_call_drawing(void)
{
    lock();
    uint32_t id = s_seen_call;
    unlock();
    return id;
}
void gallery_call_becomes(uint32_t id)
{
    if (!id) return;
    lock();
    s_seen_call = s_seen_id = id;
    s_seen_open = false;
    s_seen_us = s_seen_call_us = esp_timer_get_time();
    unlock();
}
struct cJSON *gallery_list(int most)
{
    if (!storage_ready()) return NULL;
    lock();
    bool indexed = s_indexed;
    unlock();
    if (!indexed) build_index();
    cJSON *r = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(r, "pictures");
    int64_t now = wallclock_valid() ? (int64_t)time(NULL) : 0;
    lock();
    for (int i = 0; i < s_n && most > 0; i++) {
        if (gallery_sample_id(s_items[i].id)) continue;
        most--;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "id", s_items[i].id);
        cJSON_AddStringToObject(o, "name", s_items[i].name);
        if (now && s_items[i].at) cJSON_AddNumberToObject(o, "ago", (double)(now - s_items[i].at));
        cJSON_AddBoolToObject(o, "anim", s_items[i].anim);
        cJSON_AddItemToArray(a, o);
    }
    uint32_t held = live_busy() ? s_seen_call : 0;
    if (held || s_seen_id) {
        cJSON_AddNumberToObject(r, "seen", held ? held : s_seen_id);
        cJSON_AddNumberToObject(r, "seen_ago", held || s_seen_open ? 0 : (double)((esp_timer_get_time() - s_seen_us) / 1000000));
    }
    unlock();
    return r;
}
bool gallery_file(uint32_t id, bool gif, char *p, size_t n)
{
    struct stat st;
    if (gif) snprintf(p, n, ROOT_OF "/a%08u/" DRAW_ANIM_GIF, gallery_folder(id), (unsigned)id);
    else path(p, n, id, ".jpg");
    return storage_ready() && stat(p, &st) == 0 && st.st_size > 0;
}

int gallery_ids(uint32_t *ids, int most)
{
    if (!storage_ready()) return 0;
    lock();
    bool indexed = s_indexed;
    unlock();
    if (!indexed) build_index();
    lock();
    int n = 0;
    for (int i = 0; i < s_n && n < most; i++) if (!gallery_sample_id(s_items[i].id)) ids[n++] = s_items[i].id;
    unlock();
    return n;
}
bool gallery_name(uint32_t id, char *out, size_t n, bool *anim)
{
    bool got = false;
    lock();
    for (int i = 0; i < s_n && !got; i++)
        if (s_items[i].id == id) { strlcpy(out, s_items[i].name, n); if (anim) *anim = s_items[i].anim; got = true; }
    unlock();
    return got;
}
uint16_t *gallery_picture(uint32_t id)
{
    char p[64];
    int n = 0;
    path(p, sizeof(p), id, ".jpg");
    uint16_t *px = bigbuf_get_if_room((size_t)GALLERY_GLASS * GALLERY_GLASS * 2, PSRAM_ROOM_SPARE);   // the bigger one first
    uint8_t *jpg = px ? read_all(p, &n, JPEG_MAX) : NULL;
    bool ok = jpg && camplay_decode_scaled(jpg, n, px, GALLERY_GLASS);
    heap_caps_free(jpg);
    if (!ok) { bigbuf_put(px); px = NULL; }
    return px;
}

uint32_t gallery_add(const char *jpg_path, const char *name)
{
    if (!storage_ready() || !jpg_path) return 0;
    lock();
    bool indexed = s_indexed;
    unlock();
    if (!indexed) build_index();   // (the first drawing since boot: the numbers go on from the SD card's)
    int n = 0;
    uint8_t *jpg = read_all(jpg_path, &n, JPEG_MAX);
    if (!jpg) return 0;
    lock();
    uint32_t id = s_next_id++;
    unlock();
    char p[64];
    path(p, sizeof(p), id, ".jpg");
    bool ok = write_all(p, jpg, n);
    int64_t at = wallclock_valid() ? (int64_t)time(NULL) : 0;
    if (ok) meta_write(id, name, at);
    uint16_t *px = ok ? thumb_make(jpg, n) : NULL;   // made once, here
    heap_caps_free(jpg);
    if (px) { path(p, sizeof(p), id, ".thm"); write_all(p, px, GALLERY_THUMB_BYTES); heap_caps_free(px); }
    if (ok) {
        lock();
        if (s_n >= GALLERY_MAX) s_n--;
        memmove(s_items + 1, s_items, s_n * sizeof(s_items[0]));
        s_items[0] = (gitem_t){ .id = id, .at = at };
        strlcpy(s_items[0].name, name && *name ? name : "Drawing", sizeof(s_items[0].name));
        s_n++;
        unlock();
    }
    use_log("gallery: drawing %u kept (%d KB, thumbnail %s)", (unsigned)id, n / 1024, px ? "made" : "not made");
    return ok ? id : 0;
}

void gallery_mark_anim(uint32_t id)
{
    lock();
    for (int k = 0; k < s_n; k++) if (s_items[k].id == id) s_items[k].anim = true;
    unlock();
    home_drawing_due();
}
static bool item_anim(uint32_t id)
{
    lock();
    bool a = false;
    for (int k = 0; k < s_n; k++) if (s_items[k].id == id) a = s_items[k].anim;
    unlock();
    return a;
}

// ---------------------------------------------------------------- LVGL (display lock held)
static void make_tiles(void);
static void give_end(void);
static void tile_gives(lv_obj_t *t, float e);
// An animated drawing open full screen loops its frames over its picture (the camera player, from the SD card), once
// its picture is in and nothing moves it. Its neighbours go first (two 430 KB frames to play); a swipe sideways or
// closing stops it and its picture is put back
static lv_image_dsc_t px_dsc(const uint16_t *px, int side);
static int32_t px_scale(int side);
static bool s_playing;
static bool s_full_lent;   // the open picture is the player's first buffer (26 Dec): its frames go on in that block
static void anim_stop(void)
{
    if (!s_playing) return;
    s_playing = false;
    if (!s_vimg) return;
    if (s_full_lent) {   // the frame on screen stays as the open picture; the player's other buffer goes back
        s_full_lent = false;
        int side = 0;
        uint16_t *f = camplay_take_frame(s_vimg, &side);
        lv_image_cache_drop(&s_fdsc);
        s_full = f;
        if (f) s_fdsc = px_dsc(f, side);
        else s_full_id = 0;
        lv_image_set_src(s_vimg, f ? &s_fdsc : NULL);
        if (f) lv_image_set_scale(s_vimg, px_scale(side));
        return;
    }
    camplay_stop(s_vimg);
    lv_image_set_src(s_vimg, s_full ? &s_fdsc : NULL);
}
static void nb_drop(int k);
static bool s_call_held;   // a moving drawing waits for a call or a question to end (gallery_tick)
static bool in_call(void) { return live_busy() || talk_busy(); }
static void anim_start(void)
{
    if (gallery_menu_up()) return;   // the push's card is over it: again once that goes
    if (in_call()) { s_call_held = true; return; }   // its frames are the call's room, and the card's reads its Wi-Fi's
    if (s_playing || !s_vimg || s_cur < 0 || s_cur >= s_tiles || !s_full || s_full_id != s_tile_id[s_cur]) {
        // each way out said
        if (s_cur >= 0 && s_cur < s_tiles && item_anim(s_tile_id[s_cur]))
            use_log("gallery: drawing %u not started (%s)", (unsigned)s_tile_id[s_cur],
                    s_playing ? "already playing" : !s_vimg ? "no view" : !s_full ? "no full picture yet" : "another's full picture");
        return;
    }
    if (!item_anim(s_full_id)) return;
    nb_drop(0);
    nb_drop(1);
    char clip[12];
    snprintf(clip, sizeof(clip), "g%08u", (unsigned)s_full_id);
    // open at 352 px (PSRAM in pieces): its 464 px frames play shrunk to 352, from one buffer if need be. It stayed
    // still by rule before
    int side = (int)s_fdsc.header.w;
    if (side < CAM_ALERT_PX) camplay_cap_next(side);
    else { camplay_adopt(s_full); s_full_lent = true; }   // the still in its block is the first of the pair: no third picture
    mem_map("drawing starts");   // what holds PSRAM as it starts (26 Dec)
    camplay_start(s_vimg, clip, CAMPLAY_FULL, &s_fdsc);
    s_playing = camplay_playing(s_vimg);
    if (!s_playing && s_full_lent) {   // not started: the still is ours again, or (taken and given back) gone
        s_full_lent = false;
        if (camplay_unadopt() != s_full) { lv_image_set_src(s_vimg, NULL); lv_image_cache_drop(&s_fdsc); s_full = NULL; s_full_id = 0; }
    }
    use_log("gallery: drawing %u %s (its picture %d px; the player says the size it plays at, and its frames shown at close; PSRAM largest %u KB)", (unsigned)s_full_id, s_playing ? "player started" :
            "stays still (no room to play)", side, (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}
static void bind_thumb(int i, uint16_t *px)
{
    s_thumb[i] = px;
    s_tdsc[i] = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                                              .w = GALLERY_TILE, .h = GALLERY_TILE, .stride = GALLERY_TILE * 2 },
                                  .data_size = GALLERY_THUMB_BYTES, .data = (const uint8_t *)px };
    lv_image_set_src(s_tile[i], &s_tdsc[i]);
    lv_obj_set_style_bg_opa(s_tile[i], LV_OPA_TRANSP, 0);   // its picture covers it: the grey isn't painted under it
}
static void drop_thumb(int i)
{
    if (!s_thumb[i]) return;
    if (s_tile[i]) {
        lv_image_set_src(s_tile[i], NULL);
        lv_obj_set_style_bg_opa(s_tile[i], LV_OPA_COVER, 0);
    }
    lv_image_cache_drop(&s_tdsc[i]);
    heap_caps_free(s_thumb[i]);
    s_thumb[i] = NULL;
}
// The tiles that keep pixels: in view, and rows ready past it each way (gallery_window). While it scrolls this is only
// arithmetic until a row changes: no log, no heap walk, no waiting for a picture (a memory line sat here from 25 Dec and
// walked every heap twice on each scroll step). force: what's held may have changed without the window moving
static int s_seen0, s_seen1 = -1;       // the rows on the glass (display lock)
static int s_ahead;                     // the rows ahead the window was made with
static EXT_RAM_BSS_ATTR uint32_t s_blank_at[GALLERY_MAX];   // when a tile came into view with no pixels yet (ms), 0: it had them
static int s_blanks, s_blank_ms;        // this scroll's: how many, the longest one waited
static uint32_t ms_now(void) { uint32_t t = (uint32_t)(esp_timer_get_time() / 1000); return t ? t : 1; }
static int ahead_rows(void) { return s_view && live_busy() ? -1 : s_view || live_busy() || draw_busy() ? GALLERY_AHEAD_BUSY : GALLERY_AHEAD; }
static void window_set(bool force)
{
    if (!s_grid || !s_tiles) return;
    int w0 = 0, w1 = -1, r0 = 0, r1 = -1, y = lv_obj_get_scroll_y(s_grid), ahead = ahead_rows();
    gallery_rows_seen(y, 466, s_tiles, &r0, &r1);
    if (ahead >= 0) gallery_window(y, 466, s_tiles, ahead, &w0, &w1);   // (a call over an open drawing: only its own thumbnail)
    if (!force && w0 == s_w0 && w1 == s_w1 && r0 == s_seen0 && r1 == s_seen1) return;   // (only this task writes them)
    for (int i = r0 * GALLERY_COLS; i < s_tiles && i / GALLERY_COLS <= r1; i++)
        if (!s_thumb[i] && s_tile[i] && !s_blank_at[i] && (i / GALLERY_COLS < s_seen0 || i / GALLERY_COLS > s_seen1)) {
            s_blank_at[i] = ms_now();   // on the glass before its picture: counted, so a faster scroll can't hide it
            s_blanks++;
        }
    s_seen0 = r0;
    s_seen1 = r1;
    s_ahead = ahead;
    for (int i = 0; i < s_tiles; i++) if ((i < w0 || i > w1) && i != s_cur) { drop_thumb(i); s_blank_at[i] = 0; }
    lock();
    s_w0 = w0;
    s_w1 = w1;
    unlock();
    if (s_task) xTaskNotifyGive(s_task);
}
static void window_update(void) { window_set(true); }
static void grid_scroll_cb(lv_event_t *e) { (void)e; window_set(false); }
static void grid_scroll_end_cb(lv_event_t *e)
{
    (void)e;
    int still = 0;
    for (int i = s_seen0 * GALLERY_COLS; i < s_tiles && i / GALLERY_COLS <= s_seen1; i++)
        if (s_blank_at[i]) { still++; s_blank_ms = LV_MAX(s_blank_ms, (int)(ms_now() - s_blank_at[i])); }
    if (s_blanks) use_log("gallery: scroll showed %d empty tiles, the longest for %d ms, %d still empty; %d read, %d ms each", s_blanks,
                          s_blank_ms, still, s_reads, s_reads ? s_read_us / s_reads / 1000 : 0);
    s_blanks = s_blank_ms = s_reads = s_read_us = 0;
    if (s_task) xTaskNotifyGive(s_task);   // still: the rows further on are read now
}
// a finger down, or the grid still running on: only the rows next to the glass are read, none further on
static bool grid_moving(void)
{
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED) return true;
    return s_grid && lv_obj_is_scrolling(s_grid);
}
static void view_call_room(void);
static void early_drop(void);
void gallery_call_room(void)   // any task: a call is starting (live_busy already true)
{
    bsp_display_lock(-1);
    gallery_menu_drop();   // nothing deleted
    early_drop();
    if (s_on) window_update();
    view_call_room();
    uint32_t id = gallery_call_drawing();
    bool over = id && gallery_drawing_up();
    bool full = s_full && s_full_id == id;   // (at the glass's size, decoded already; let go for the call: its thumbnail)
    if (over) gallery_talk_mine(id, full ? s_full : s_cur >= 0 && s_tile_id[s_cur] == id ? s_thumb[s_cur] : NULL, full ? (int)s_fdsc.header.w : GALLERY_TILE);   // its bubble made now, before the call's own memory
    bsp_display_unlock();
    gallery_talk_begin(id, over, id && item_anim(id));
}

static void opa_exec(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }
static void pill_fade_cb(lv_timer_t *t)
{
    lv_timer_delete(t);
    if (!s_pill) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_pill);
    lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_duration(&a, 300);
    lv_anim_set_exec_cb(&a, opa_exec);
    lv_anim_start(&a);
}
static void view_show(int i);
static void grow_free(void);
static lv_image_dsc_t px_dsc(const uint16_t *px, int side)
{
    return (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = side, .h = side,
                                         .stride = side * 2 },
                             .data_size = (uint32_t)side * side * 2, .data = (const uint8_t *)px };
}
static int32_t px_scale(int side) { return gallery_full_scale(side); }   // 1:1 at the glass's size
static void nb_drop(int k)
{
    s_nb_id[k] = 0;
    if (!s_nb[k]) return;
    lv_image_cache_drop(&s_nbdsc[k]);
    bigbuf_put(s_nb[k]);
    s_nb[k] = NULL;
}
// The grow (22 Dec): the full picture's decode waited
// for nothing and ran beside it, and the thumbnail was scaled smooth every frame. Now: nearest-pixel scaling while it moves
// (the smooth one again on its last frame), and the decode starts once it has landed. Frames counted: "gallery: grow".
static lv_obj_t *s_side[2];   // full screen's neighbours while paging: [0] newer (left), [1] older (right)
static bool s_paging;
static bool s_hold_full;   // a grow is about to start: the full picture waits for its landing (grow_done)
static uint16_t *volatile s_gbuf;   // the grow's one full-screen picture, drawn by hand each frame (no LVGL scaling)
static lv_image_dsc_t s_gdsc;
static lv_area_t s_grect;
static uint32_t s_quick;   // thumbnails drawn row by row this swipe (thumb_quick_cb), for its line
static ui_drag_t s_pg, s_dg;   // the sideways pager's finger, and the swipe down's
static float s_pg_x;   // the strip's x (page i at -i * UI_PAGER_W), the spring's
static uint32_t s_pg_frames;
static int64_t s_pg_us;
static bool s_shrinking;   // on its way back into its tile: no longer an open drawing
static bool s_growing, s_dragging, s_dragged;   // s_dragged: this press moved it (no tap after)
static lv_point_t s_drag_down, s_drag_from, s_drag_to;
static uint32_t s_drag_frames;
static int64_t s_drag_us;
static uint32_t s_grow_frames;
static int64_t s_grow_us;
static void grow_exec(void *o, int32_t v);
static void view_close(void)
{
    if (s_view) home_mic_hide_now();
    if (!s_view) return;
    give_end();              // (it draws on the image that goes)
    anim_stop();
    lv_anim_delete(s_pill, NULL);
    gp_spring_stop(s_vimg);
    s_growing = false;   // (a grow going goes with the image)
    s_shrinking = s_call_held = false;
    s_dragging = false;
    grow_free();
    lv_obj_delete(s_view);   // its image, dots and pill with it
    gp_spring_stop(&s_pg_x);   // (a settle going: its frames would touch what just went)
    s_view = s_vimg = s_dots = s_pill = s_plabel = s_ptime = s_side[0] = s_side[1] = NULL;
    s_paging = false;
    if (s_full) { lv_image_cache_drop(&s_fdsc); bigbuf_put(s_full); s_full = NULL; }
    s_full_id = 0;
    nb_drop(0);
    nb_drop(1);
    if (s_pal_lent) { arena_lend(SPR_LEND_GVIEW, false); s_pal_lent = false; }   // back, unless another holds them
    int was = s_cur;
    s_cur = -1;
    if (was >= 0 && was < s_tiles) seen_set(s_tile_id[was], false);
    lock();
    s_want_full = 0;
    unlock();
    if (was >= 0) window_update();
}
// ---- a call or a question over the open drawing (29 Dec: the talk button closed the Gallery and went home)
uint32_t gallery_drawing_id(void) { return gallery_drawing_up() && s_cur >= 0 && s_cur < s_tiles ? s_tile_id[s_cur] : 0; }
bool gallery_drawing_up(void) { return s_on && s_view && !s_shrinking; }
static void view_thumb(void)   // no picture of its own just now: its thumbnail, till the worker reads it again
{
    if (s_full || !s_vimg || s_cur < 0) return;
    lv_image_set_src(s_vimg, s_thumb[s_cur] ? &s_tdsc[s_cur] : NULL);
    lv_image_set_scale(s_vimg, 256 * 466 / GALLERY_TILE);
    lock();
    s_want_full = s_tile_id[s_cur];
    unlock();
}
static void anim_hold(void)   // the frame on screen stays
{
    if (!s_playing) return;
    anim_stop();
    s_call_held = true;
    view_thumb();   // (no frame to keep yet)
}
static void view_call_room(void)   // display lock held; what the open drawing needn't hold during a call goes
{
    lock();
    bool goes_on = s_seen_call && !s_on && nav_chat_open() && esp_timer_get_time() - s_seen_call_us < GALLERY_TALK_ON_S * 1000000LL;
    if (gallery_drawing_up() && s_cur >= 0) { s_seen_call = s_tile_id[s_cur]; s_seen_call_us = esp_timer_get_time(); }
    else if (!goes_on) s_seen_call = 0;   // (from Messages, just after a change: still about that drawing)
    unlock();
    if (!s_on || !s_view) return;
    anim_hold();
    nb_drop(0);
    nb_drop(1);
    camplay_cam_closed();   // the decoder's tables: internal RAM
    const char *how = "none yet";
    if (s_full) {
        gallery_call_t c = gallery_call_pic(bigbuf_is_fixed(s_full), bigbuf_fixed_free(), heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        how = "stays";
        if (c == GC_MOVE) {
            uint16_t *to = bigbuf_get_if_room((size_t)GALLERY_GLASS * GALLERY_GLASS * 2, PSRAM_ROOM_SPARE);
            if (to) {
                memcpy(to, s_full, s_fdsc.data_size);
                lv_image_cache_drop(&s_fdsc);
                bigbuf_put(s_full);
                s_full = to;
                s_fdsc.data = (const uint8_t *)to;
                lv_image_set_src(s_vimg, &s_fdsc);
                how = "moved to the face's block";
            }
        } else if (c == GC_SMALL) {
            lv_image_set_src(s_vimg, NULL);
            lv_image_cache_drop(&s_fdsc);
            bigbuf_put(s_full);
            s_full = NULL;
            s_full_id = 0;
            view_thumb();
            how = "its thumbnail stands in";
        }
    }
    bigbuf_trim_all();   // back to the heap now, not in 3 s
    use_log("gallery: a call over drawing %u: its picture %s; PSRAM free %u largest %u KB, internal %u/%u KB",
            (unsigned)(s_cur >= 0 ? s_tile_id[s_cur] : 0), how, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
}
static void out_final(const char *why);
void gallery_tick(void)
{
    if (!s_on) return;
    if (gallery_menu_up() && (in_call() || avatar_rest_stage())) gallery_menu_drop();   // nothing deleted
    if (avatar_rest_stage()) out_final("asleep");
    if (!s_view) return;
    static bool was;
    if (in_call()) { was = true; anim_hold(); return; }
    if (was && s_task) xTaskNotifyGive(s_task);   // over: what waited for it is read now (the picture, the tiles)
    if (was) window_update();
    was = false;
    if (!s_call_held || !s_full || s_playing || s_paging || s_growing || s_dragging || s_shrinking || gallery_menu_up()) return;
    s_call_held = false;
    anim_start();
}
// Swipe down to put it back (22 Dec: swiping down was jerky): the picture
// follows the finger 1:1 (moved, never scaled while it follows; the background holds still), then on letting go it
// springs into its tile (the shared one), or springs back full screen if it hadn't gone far. Frames counted: "gallery: drag".
#define DRAG_START_PX 10
#define DRAG_CLOSE_PX 90
static void shrink_exec(void *o, int32_t v)   // v 0..1000: from where the finger left it (full size) into its tile
{
    lv_obj_t *im = o;
    float k = v / 1000.0f;
    int32_t to = 256 * 466 / GALLERY_TILE;
    lv_image_set_scale(im, (uint32_t)(to + (256 - to) * k));
    lv_obj_set_style_translate_x(im, (int32_t)(s_drag_from.x + (s_drag_to.x - s_drag_from.x) * k), 0);
    lv_obj_set_style_translate_y(im, (int32_t)(s_drag_from.y + (s_drag_to.y - s_drag_from.y) * k), 0);
}
static void shrink_done(void *o) { (void)o; ui_meas_end("gallery shrink"); view_close(); }
static void back_exec(void *o, int32_t v)   // v 1000..0: back to the middle
{
    float k = v / 1000.0f;
    lv_obj_set_style_translate_x(o, (int32_t)(s_drag_from.x * k), 0);
    lv_obj_set_style_translate_y(o, (int32_t)(s_drag_from.y * k), 0);
}
static bool settling(void) { return lv_anim_get(s_vimg, NULL) || gp_spring_running(s_vimg); }
static void drag_end_log(void)
{
    int ms = (int)((esp_timer_get_time() - s_drag_us) / 1000);
    use_log("gallery: drag %.1f fps (%lu frames in %d ms, %s)", ms > 0 ? s_drag_frames * 1000.0f / ms : 0.0f,
            (unsigned long)s_drag_frames, ms, s_full && s_fdsc.header.w == GALLERY_GLASS ? "1:1" : "scaled");
}
static void drag_release(void)
{
    s_dragging = false;
    drag_end_log();
    ui_meas_end("gallery drag");
    s_drag_from.x = lv_obj_get_style_translate_x(s_vimg, 0);
    s_drag_from.y = lv_obj_get_style_translate_y(s_vimg, 0);
    // put back on the shared rule: past DRAG_CLOSE_PX, or a flick down that would carry it there (ui_drag)
    bool close = s_drag_from.y > 0 && ui_drag_past_half((float)s_drag_from.y, ui_drag_velocity(&s_dg), 2.0f * DRAG_CLOSE_PX);
    lv_obj_t *t = s_cur >= 0 && s_cur < s_tiles ? s_tile[s_cur] : NULL;
    if (close && t && s_thumb[s_cur]) {   // into its tile: its thumbnail, the same picture, shrinks there
        lv_area_t r;
        lv_obj_get_coords(t, &r);
        s_drag_to.x = (r.x1 + r.x2) / 2 - 233;
        s_drag_to.y = (r.y1 + r.y2) / 2 - 233;
        lv_anim_delete(s_pill, NULL);
        lv_obj_add_flag(s_pill, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_dots, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_opa(s_view, LV_OPA_TRANSP, 0);   // the grid shows round it as it lands
        lv_image_set_src(s_vimg, &s_tdsc[s_cur]);
        lv_image_set_antialias(s_vimg, false);
        ui_meas_begin("gallery shrink");
        s_shrinking = true;
        ui_grow_spring(s_vimg, shrink_exec, shrink_done, 0, 1000);
        gp_spring_leaves(s_vimg);   // done as it gets there: the grid is a finger's again
    } else if (close) {
        view_close();
        return;
    } else ui_grow_spring(s_vimg, back_exec, NULL, 1000, 0);
}
// Side to side on the shared swipe (22 Dec):
// ui_drag 1:1, the neighbour beside it from its thumbnail (never black), the ends stretch on the
// shared band, a flick or half a page turns it on the shared curve. Frames counted: "gallery: page".
static void page_put(int32_t off)
{
    lv_obj_set_style_translate_x(s_vimg, off, 0);
    if (s_side[0]) lv_obj_set_style_translate_x(s_side[0], off - UI_PAGER_W, 0);
    if (s_side[1]) lv_obj_set_style_translate_x(s_side[1], off + UI_PAGER_W, 0);
}
// A drawing shown from its thumbnail while a finger moves it: the neighbour not decoded yet, and the one just turned to
// (its full picture takes 0.6-0.9 s more). LVGL scaled each 3x through its transform in every frame: 4-7 fps on 28 Dec,
// and the "enlarge once" of that morning needed a 424 KB block the open picture was still waiting for. Now drawn
// as Faces does (pal_fast_blit): nearest-pixel rows straight into the strip, no block, so no room to run out of and
// nothing to give back to a call. At rest LVGL draws it smooth as before.
static void thumb_quick_cb(lv_event_t *e)   // LV_EVENT_DRAW_MAIN, before the image's own draw (PREPROCESS)
{
    lv_obj_t *im = lv_event_get_target_obj(e);
    const void *src = lv_image_get_src(im);
    if (!src || lv_image_src_get_type(src) != LV_IMAGE_SRC_VARIABLE) return;
    const lv_image_dsc_t *d = src;
    int scale = (int)lv_image_get_scale(im);
    if (!pal_fast_wanted(s_paging || s_dragging || s_shrinking, d->header.cf == LV_COLOR_FORMAT_RGB565 && d->data,
                         lv_obj_get_style_opa_recursive(im, 0), scale, (int)lv_image_get_rotation(im)))
        return;   // a full picture (1:1), or at rest: LVGL's
    lv_layer_t *layer = lv_event_get_layer(e);
    if (!layer || !layer->draw_buf || layer->color_format != LV_COLOR_FORMAT_RGB565) return;
    if (!ui_layer_drain(layer, "gallery move")) return;   // what's under it first
    lv_point_t pv;
    lv_image_get_pivot(im, &pv);
    lv_area_t co;
    lv_obj_get_coords(im, &co);
    pal_rect_t r = pal_fast_rect(co.x1, co.y1, (int32_t)d->header.w, (int32_t)d->header.h, pv.x, pv.y, scale);
    const lv_area_t *c = &layer->_clip_area;
    pal_rect_t clip = { c->x1, c->y1, c->x2, c->y2 };
    pal_fast_blit((uint16_t *)layer->draw_buf->data, (int32_t)layer->draw_buf->header.stride / 2, layer->buf_area.x1,
                  layer->buf_area.y1, clip, (const uint16_t *)d->data, (int32_t)d->header.w, (int32_t)d->header.h,
                  (int32_t)d->header.stride / 2, r);
    s_quick++;
    lv_event_stop_processing(e);   // not drawn again by the image
}
static void thumb_quick(lv_obj_t *im) { lv_obj_add_event_cb(im, thumb_quick_cb, (lv_event_code_t)(LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS), NULL); }
static lv_obj_t *side_make(int i, int at)
{
    if (i < 0 || i >= s_tiles) return NULL;
    int k = i < s_cur ? 0 : 1;
    bool full = s_nb[k] && s_nb_id[k] == s_tile_id[i];
    if (!full && !s_thumb[i]) return NULL;
    lv_obj_t *im = lv_image_create(s_view);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_antialias(im, false);   // nearest pixel while it moves
    thumb_quick(im);
    if (full) {   // decoded once when the open one landed: moved 1:1, never scaled
        lv_image_set_src(im, &s_nbdsc[k]);
        lv_image_set_scale(im, px_scale(s_nbdsc[k].header.w));
    } else {   // not ready yet: its thumbnail, scaled (thumb_quick_cb)
        lv_image_set_src(im, &s_tdsc[i]);
        lv_image_set_scale(im, 256 * 466 / GALLERY_TILE);
    }
    lv_obj_center(im);
    lv_obj_set_style_translate_x(im, at, 0);
    lv_obj_move_to_index(im, 0);   // under the dots and the caption
    return im;
}
static void page_begin(lv_point_t p)
{
    home_mic_hide_now();   // (back once it rests)
    anim_stop();   // (a swipe to the next: the picture moves, not its frames)
    s_paging = s_dragged = true;
    s_pg_frames = 0;
    s_pg_us = esp_timer_get_time();
    ui_meas_begin("gallery page");
    ui_drag_begin(&s_pg, p.x);
    s_pg_x = -s_cur * UI_PAGER_W;
    lv_anim_delete(s_vimg, NULL);
    lv_anim_delete(s_pill, NULL);
    lv_obj_set_style_opa(s_pill, LV_OPA_TRANSP, 0);
    s_side[0] = side_make(s_cur - 1, -UI_PAGER_W);
    s_side[1] = side_make(s_cur + 1, UI_PAGER_W);
    s_quick = 0;
}
// On the shared carousel (23 Dec: it snapped back before showing the next picture; now the same carousel as Music;
// the settle ran to the wrong side, then the
// swap). ui_carousel: the strip's x across every drawing, the flick projected one page a swipe, Sonos' spring, and
// the next drawing shown only once the spring has settled on it (page_settled).
static int s_pg_to;
static uint32_t s_pg_held_frames;   // frames while the finger had it (the rest: the settle)
static int s_pg_held_ms;
static void page_apply(void *o, int32_t x)
{
    (void)o;
    s_pg_x = (float)x;
    page_put(x + s_cur * UI_PAGER_W);
}
static void page_settled(void *o)
{
    (void)o;
    int to = s_pg_to;
    for (int k = 0; k < 2; k++) if (s_side[k]) { lv_obj_delete(s_side[k]); s_side[k] = NULL; }
    s_paging = false;
    ui_meas_end("gallery page");
    int ms = (int)((esp_timer_get_time() - s_pg_us) / 1000);
    int sm = ms - s_pg_held_ms;
    uint32_t sf = s_pg_frames - s_pg_held_frames;
    use_log("gallery: page %.1f fps (%lu frames in %d ms; finger %.1f fps, settle %.1f fps; sides %s/%s, open %s, %lu quick, %s)",
            ms > 0 ? s_pg_frames * 1000.0f / ms : 0.0f, (unsigned long)s_pg_frames, ms,
            s_pg_held_ms > 0 ? s_pg_held_frames * 1000.0f / s_pg_held_ms : 0.0f, sm > 0 ? sf * 1000.0f / sm : 0.0f,
            s_nb[0] ? "full" : "thumb", s_nb[1] ? "full" : "thumb", s_full ? "full" : "thumb", (unsigned long)s_quick,
            to == s_cur ? "back" : "turned");
    if (to != s_cur && to >= 0 && to < s_tiles) view_show(to);   // (the strip is already there: no jump)
    else {
        page_put(0);
        if (!s_full && s_vimg) lv_obj_invalidate(s_vimg);   // still its thumbnail: smooth again at rest
    }
}
static void page_release(lv_point_t p)
{
    page_apply(NULL, (int32_t)ui_carousel_follow(-s_cur * UI_PAGER_W + ui_drag_move(&s_pg, p.x), s_tiles, UI_PAGER_W));
    s_pg_held_frames = s_pg_frames;
    s_pg_held_ms = (int)((esp_timer_get_time() - s_pg_us) / 1000);
    float v = ui_drag_velocity(&s_pg);
    int to = ui_carousel_target(s_pg_x, v, s_cur, s_tiles, UI_PAGER_W);
    if (to != s_cur && !s_side[to < s_cur ? 0 : 1]) to = s_cur;   // no picture there: back
    s_pg_to = to;
    ui_carousel_settle(&s_pg_x, page_apply, page_settled, s_pg_x, to, UI_PAGER_W, v);
}
static void view_event_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) {
        if (s_paging && !gp_spring_running(&s_pg_x)) { s_pg_to = s_cur; page_settled(NULL); }   // the last touch was dropped without a word
        lv_indev_get_point(lv_indev_active(), &s_drag_down);
        s_dragging = s_dragged = false;
        return;
    }
    if (c == LV_EVENT_PRESSING && s_vimg) {
        lv_point_t p;
        lv_indev_get_point(lv_indev_active(), &p);
        int dx = p.x - s_drag_down.x, dy = p.y - s_drag_down.y;
        if (s_paging) {
            if (gp_spring_running(&s_pg_x)) return;   // settling: it finishes first
            page_apply(NULL, (int32_t)ui_carousel_follow(-s_cur * UI_PAGER_W + ui_drag_move(&s_pg, p.x), s_tiles, UI_PAGER_W));
            return;
        }
        if (!s_dragging) {
            if (LV_ABS(dx) >= DRAG_START_PX && LV_ABS(dx) > LV_ABS(dy) && !s_growing && !settling() &&
                !voicechat_bar_home()) {   // (while you talk it stays this drawing)
                page_begin(p);   // sideways: the next or the last one follows the finger
                return;
            }
            if (dy < DRAG_START_PX || LV_ABS(dx) > dy || s_growing || s_shrinking) return;   // down, mostly: else a swipe or a tap
            s_dragging = s_dragged = true;
            home_mic_hide_now();
            gp_spring_stop(s_vimg);   // (caught on its way back: on from there)
            const int ox = lv_obj_get_style_translate_x(s_vimg, 0), oy = lv_obj_get_style_translate_y(s_vimg, 0);
            s_drag_down = (lv_point_t){ p.x - ox, p.y - oy };   // (no jump: it follows from here)
            ui_drag_begin(&s_dg, p.y);
            s_dg.p0 -= oy;
            dx = ox;
            s_drag_frames = 0;
            s_drag_us = esp_timer_get_time();
            ui_meas_begin("gallery drag");
            lv_anim_delete(s_pill, NULL);
            lv_obj_set_style_opa(s_pill, LV_OPA_TRANSP, 0);
        }
        dy = ui_drag_move(&s_dg, p.y);   // (the shared drag: its speed counts when it's let go)
        lv_obj_set_style_translate_x(s_vimg, dx, 0);
        lv_obj_set_style_translate_y(s_vimg, dy, 0);
        return;
    }
    if ((c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) && s_paging && !gp_spring_running(&s_pg_x)) {
        lv_point_t p;
        lv_indev_get_point(lv_indev_active(), &p);
        page_release(p);
        return;
    }
    if ((c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) && s_dragging) { drag_release(); return; }
    if (c == LV_EVENT_SHORT_CLICKED) { if (!s_dragged && !voicechat_bar_home()) view_close(); return; }   // (a stray tap never ends a call)
    if (c != LV_EVENT_GESTURE || s_dragged) return;
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
    lv_indev_wait_release(lv_indev_active());
    if (d == LV_DIR_TOP) view_close();   // (sideways is the pager's: page_begin)
}
void gallery_view_touch(lv_event_t *e) { if (s_view) view_event_cb(e); }
bool gallery_dragged(void) { return s_dragged; }
unsigned gallery_rest_id(void)
{
    if (!gallery_drawing_up() || s_cur < 0 || s_growing || s_paging || s_dragging || gallery_menu_up() || !s_vimg || settling()) return 0;
    return s_tile_id[s_cur];
}
static void view_dots(void)   // the shared dots (ui_pager: small dots, the one you're on a long pill), a window of them
{
    int f = 0, k = 0;
    gallery_dots(s_tiles, s_cur, &f, &k);
    if (s_dots) lv_obj_delete(s_dots);
    s_dots = ui_dots_create(s_view, k);
    // where every pager's dots sit, at the bottom of the glass (23 Dec: the dots belong at the bottom of the screen),
    // under the caption (its bottom CAP_BOTTOM up)
    ui_dots_set(s_dots, s_cur - f);
}
static int s_slides;   // tiles on their way over a deleted one's place
static uint32_t s_slide_frames;
static void slide_stop(void);
static void grow_frame_cb(lv_event_t *e);
static bool view_pushed(lv_obj_t *o, int how);
static void give_ready(lv_obj_t *t, bool on);
static void gives(lv_obj_t *t, float size);
static const char *push_no(void);
static const press_kind_t VIEW_PUSH = { .then = view_pushed, .most = PRESS_MOST, .give = gives, .ready = give_ready, .no = push_no };
static void view_show(int i)   // the drawing i full screen: its thumbnail scaled up at once, its full picture when decoded
{
    if (i < 0 || i >= s_tiles) return;
    if (!s_view) {
        s_view = lv_obj_create(s_panel);
        lv_obj_remove_style_all(s_view);
        lv_obj_set_size(s_view, 466, 466);
        lv_obj_set_style_bg_color(s_view, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(s_view, LV_OPA_COVER, 0);
        lv_obj_add_flag(s_view, LV_OBJ_FLAG_CLICKABLE | UI_DRAG_OWN_VERTICAL);   // (a pull down is the drawing's, back to the grid; never the app's, home: 30 Dec)
        lv_obj_remove_flag(s_view, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(s_view, view_event_cb, LV_EVENT_ALL, NULL);
        press_force_arm(s_view, &VIEW_PUSH);
        static bool hooked;   // frames counted for the grow and the drag
        if (!hooked) { lv_display_add_event_cb(lv_display_get_default(), grow_frame_cb, LV_EVENT_RENDER_READY, NULL); hooked = true; }
        s_vimg = lv_image_create(s_view);
        lv_obj_remove_flag(s_vimg, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_center(s_vimg);
        thumb_quick(s_vimg);
        s_pal_lent = sprites_active();   // the pal is covered: its frames make room (its own hold, 26 Dec)
        if (s_pal_lent) arena_lend(SPR_LEND_GVIEW, true);
        s_pill = lv_obj_create(s_view);
        lv_obj_remove_style_all(s_pill);
        lv_obj_remove_flag(s_pill, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);   // the finger is the drawing's there too: it lies over the glass's middle, faded out as well, and took every push, tap and pull that began on it (31 Dec)
        // The caption sizes to its words (22 Dec: a fixed height cut it off):
        // the prompt in up to 2 lines (then "..."), the time on its own line under it, the box clear of the round edge
        lv_obj_set_size(s_pill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(s_pill, CAP_PAD_X, 0);
        lv_obj_set_style_pad_ver(s_pill, CAP_PAD_Y, 0);
        lv_obj_set_style_pad_row(s_pill, 2, 0);
        lv_obj_set_flex_flow(s_pill, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(s_pill, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_radius(s_pill, 24, 0);
        lv_obj_set_style_bg_color(s_pill, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(s_pill, LV_OPA_60, 0);
        lv_obj_align(s_pill, LV_ALIGN_BOTTOM_MID, 0, -CAP_BOTTOM);
        s_plabel = lv_label_create(s_pill);
        lv_obj_set_style_text_font(s_plabel, &inter_regular_22, 0);
        lv_obj_set_style_text_color(s_plabel, lv_color_white(), 0);
        lv_obj_set_style_text_align(s_plabel, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(s_plabel, LV_LABEL_LONG_DOT);
        lv_obj_set_width(s_plabel, CAP_TEXT_W);
        s_ptime = lv_label_create(s_pill);
        lv_obj_set_style_text_font(s_ptime, &inter_semibold_16, 0);
        lv_obj_set_style_text_color(s_ptime, lv_color_hex(0xB8B8C0), 0);
    }
    int was = s_cur;
    anim_stop();
    s_cur = i;
    seen_set(s_tile_id[i], true);
    if (was != i) window_update();   // (the one left may be off the grid's window)
    int nk = -1;   // landed on a neighbour already decoded: its pixels at once, the one left becomes the other neighbour
    for (int j = 0; j < 2; j++) if (s_nb[j] && s_nb_id[j] == s_tile_id[i]) nk = j;
    lv_image_set_src(s_vimg, NULL);
    if (nk >= 0) {
        uint16_t *old = s_full;
        uint32_t old_id = s_full_id;
        lv_image_dsc_t old_dsc = s_fdsc;
        lv_image_cache_drop(&s_fdsc);
        nb_drop(1 - nk);   // the far one
        s_full = s_nb[nk];
        s_fdsc = s_nbdsc[nk];
        s_full_id = s_nb_id[nk];
        lv_image_cache_drop(&s_nbdsc[nk]);
        s_nb[nk] = NULL;
        s_nb_id[nk] = 0;
        if (old && was >= 0 && old_id == s_tile_id[was] && LV_ABS(was - i) == 1) {
            s_nb[1 - nk] = old;
            s_nbdsc[1 - nk] = old_dsc;
            s_nb_id[1 - nk] = old_id;
        } else bigbuf_put(old);
    } else {
        if (s_full) { lv_image_cache_drop(&s_fdsc); bigbuf_put(s_full); s_full = NULL; }
        s_full_id = 0;
        if (was != i) { nb_drop(0); nb_drop(1); }   // (a tap from the grid: a fresh three)
    }
    lv_anim_delete(s_vimg, grow_exec);   // (no grow_done then: settled here)
    grow_free();
    s_growing = false;
    lv_image_set_antialias(s_vimg, true);
    lv_obj_set_style_translate_x(s_vimg, 0, 0);
    lv_obj_set_style_translate_y(s_vimg, 0, 0);
    if (s_full) {   // its full picture already (the neighbour decoded while the last one was up)
        lv_image_set_src(s_vimg, &s_fdsc);
        lv_image_set_scale(s_vimg, px_scale(s_fdsc.header.w));
        anim_start();
    } else if (s_thumb[i]) {   // its thumbnail scaled up at once (3x): never black
        lv_image_set_src(s_vimg, &s_tdsc[i]);
        lv_image_set_scale(s_vimg, 256 * 466 / GALLERY_TILE);
    } else lv_image_set_src(s_vimg, NULL);
    view_dots();
    lock();
    gitem_t it = { 0 };
    for (int k = 0; k < s_n; k++) if (s_items[k].id == s_tile_id[i]) it = s_items[k];
    s_want_full = s_full ? 0 : s_tile_id[i];
    unlock();
    char when[40] = "";
    if (it.at > 0) gallery_when((time_t)it.at, time(NULL), when, sizeof(when));
    lv_obj_set_height(s_plabel, LV_SIZE_CONTENT);
    lv_label_set_text(s_plabel, it.name[0] ? it.name : "Drawing");
    lv_obj_update_layout(s_plabel);
    int32_t two = 2 * lv_font_get_line_height(&inter_regular_22);
    if (lv_obj_get_height(s_plabel) > two) lv_obj_set_height(s_plabel, two);   // 2 lines, then "..."
    lv_label_set_text(s_ptime, when);
    if (when[0]) lv_obj_remove_flag(s_ptime, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_ptime, LV_OBJ_FLAG_HIDDEN);
    lv_anim_delete(s_pill, NULL);
    lv_obj_set_style_opa(s_pill, LV_OPA_COVER, 0);
    lv_timer_t *t = lv_timer_create(pill_fade_cb, PILL_MS, NULL);
    lv_timer_set_repeat_count(t, 1);
    if (s_task && !s_growing && !s_hold_full) xTaskNotifyGive(s_task);   // (growing: its end asks for the full picture, grow_done)
}

// The grow without LVGL's scaling (22 Dec: 19-21 fps, ~50 ms a frame in its transform): one full-screen RGB565
// picture, the thumbnail drawn into it by hand at this frame's size (nearest pixel, a column map, a row at a time),
// only the rows it covered or covers now redrawn and sent. Without room for it, LVGL scales the thumbnail as before.
static void grow_paint(int i, const lv_area_t *r)
{
    const lv_area_t was = s_grect;
    for (int y = was.y1; y <= was.y2; y++)   // what it covered before: black again (it only grows, so mostly inside)
        if (y < r->y1 || y > r->y2) memset(s_gbuf + y * 466 + was.x1, 0, (size_t)(was.x2 - was.x1 + 1) * 2);
        else {
            if (was.x1 < r->x1) memset(s_gbuf + y * 466 + was.x1, 0, (size_t)(r->x1 - was.x1) * 2);
            if (was.x2 > r->x2) memset(s_gbuf + y * 466 + r->x2 + 1, 0, (size_t)(was.x2 - r->x2) * 2);
        }
    int w = r->x2 - r->x1 + 1, h = r->y2 - r->y1 + 1;
    static uint8_t xmap[466];
    for (int x = 0; x < w; x++) xmap[x] = (uint8_t)(x * GALLERY_TILE / w);
    const uint16_t *src = s_thumb[i];
    for (int y = 0; y < h; y++) {
        const uint16_t *sr = src + (y * GALLERY_TILE / h) * GALLERY_TILE;
        uint16_t *d = s_gbuf + (r->y1 + y) * 466 + r->x1;
        for (int x = 0; x < w; x++) d[x] = sr[xmap[x]];
    }
    lv_area_t u = { LV_MIN(was.x1, r->x1), LV_MIN(was.y1, r->y1), LV_MAX(was.x2, r->x2), LV_MAX(was.y2, r->y2) };
    s_grect = *r;
    lv_image_cache_drop(&s_gdsc);
    lv_obj_invalidate_area(s_vimg, &u);
}
static void grow_exec(void *o, int32_t v)   // v 0..256: from the tile (1:1, where it sat) to the whole glass
{
    lv_obj_t *im = o;
    int32_t dx = (int32_t)(intptr_t)lv_obj_get_user_data(im);
    if (s_gbuf && s_cur >= 0 && s_thumb[s_cur]) {
        int32_t side = GALLERY_TILE + (466 - GALLERY_TILE) * v / 256;
        int32_t cx = 233 + (int16_t)(dx >> 16) * (256 - v) / 256, cy = 233 + (int16_t)(dx & 0xFFFF) * (256 - v) / 256;
        lv_area_t r = { cx - side / 2, cy - side / 2, cx - side / 2 + side - 1, cy - side / 2 + side - 1 };
        if (r.x1 < 0) { r.x2 -= r.x1; r.x1 = 0; }
        if (r.y1 < 0) { r.y2 -= r.y1; r.y1 = 0; }
        if (r.x2 > 465) { r.x1 -= r.x2 - 465; r.x2 = 465; }
        if (r.y2 > 465) { r.y1 -= r.y2 - 465; r.y2 = 465; }
        grow_paint(s_cur, &r);
        return;
    }
    int32_t to = 256 * 466 / GALLERY_TILE;
    lv_image_set_scale(im, 256 + (to - 256) * v / 256);
    lv_obj_set_style_translate_x(im, (int16_t)(dx >> 16) * (256 - v) / 256, 0);
    lv_obj_set_style_translate_y(im, (int16_t)(dx & 0xFFFF) * (256 - v) / 256, 0);
}
static uint16_t *gallery_full_px(int side, bool moving)   // the open picture's pixels
{
    size_t n = (size_t)side * side * 2;
    if (!moving) return bigbuf_get_pic(n, false);
    uint16_t *px = heap_caps_aligned_alloc(16, n, MALLOC_CAP_SPIRAM);
    return px ? px : bigbuf_get_pic(n, false);   // no heap room: the block; the player then plays smaller or from one buffer
}
static void grow_free(void)   // the hand-drawn grow's picture goes; the thumbnail, scaled up, in its place
{
    if (!s_gbuf) return;
    if (s_vimg) {
        if (s_cur >= 0 && s_thumb[s_cur]) { lv_image_set_src(s_vimg, &s_tdsc[s_cur]); lv_image_set_scale(s_vimg, 256 * 466 / GALLERY_TILE); }
        else lv_image_set_src(s_vimg, NULL);
    }
    lv_image_cache_drop(&s_gdsc);
    bigbuf_put(s_gbuf);
    s_gbuf = NULL;
}
static void grow_done(lv_anim_t *a)
{
    (void)a;
    grow_free();   // (first: the worker waits for its picture to go before it measures the room)
    s_growing = false;   // its thumbnail, smooth at full size, till the full picture comes
    ui_meas_end("gallery grow");
    lv_image_set_antialias(s_vimg, true);   // at rest: smooth
    int ms = (int)((esp_timer_get_time() - s_grow_us) / 1000);
    use_log("gallery: grow %.1f fps (%lu frames in %d ms)", ms > 0 ? s_grow_frames * 1000.0f / ms : 0.0f, (unsigned long)s_grow_frames, ms);
    if (s_task) xTaskNotifyGive(s_task);   // now the full picture
}
static void grow_frame_cb(lv_event_t *e) { (void)e; if (s_growing) s_grow_frames++; if (s_dragging) s_drag_frames++; if (s_paging) s_pg_frames++; if (s_slides) s_slide_frames++; }
static void grow_from(lv_obj_t *tile)
{
    s_growing = true;
    s_grow_frames = 0;
    s_grow_us = esp_timer_get_time();
    ui_meas_begin("gallery grow");
    lv_image_set_antialias(s_vimg, false);   // nearest pixel while it moves
    // (black: the view's own colour) a frame block, the face's lent ones first; only with room (27 Dec: PSRAM's
    // largest 32 KB): else the thumbnail grows, scaled by LVGL, as before the hand-drawn grow
    s_gbuf = bigbuf_get_if_room(466 * 466 * 2, PSRAM_ROOM_SPARE);
    if (s_gbuf) memset(s_gbuf, 0, 466 * 466 * 2);
    if (s_gbuf) {
        s_gdsc = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                                               .w = 466, .h = 466, .stride = 466 * 2 },
                                   .data_size = 466 * 466 * 2, .data = (const uint8_t *)s_gbuf };
        s_grect = (lv_area_t){ 233, 233, 233, 233 };
        lv_image_set_src(s_vimg, &s_gdsc);
        lv_image_set_scale(s_vimg, 256);
    }
    lv_area_t a;
    lv_obj_get_coords(tile, &a);
    int16_t x = (int16_t)((a.x1 + a.x2) / 2 - 233), y = (int16_t)((a.y1 + a.y2) / 2 - 233);
    lv_obj_set_user_data(s_vimg, (void *)(intptr_t)(((int32_t)x << 16) | (uint16_t)y));
    lv_anim_t an;
    lv_anim_init(&an);
    lv_anim_set_var(&an, s_vimg);
    lv_anim_set_values(&an, 0, 256);
    lv_anim_set_duration(&an, 220);
    lv_anim_set_path_cb(&an, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&an, grow_exec);
    lv_anim_set_completed_cb(&an, grow_done);
    grow_exec(s_vimg, 0);
    lv_anim_start(&an);
}
static int tile_at(const lv_obj_t *t)   // (they move up as one is deleted)
{
    for (int i = 0; i < s_tiles; i++) if (s_tile[i] == t) return i;
    return -1;
}
static bool tile_pushed(lv_obj_t *t, int how);
static const press_kind_t TILE_PUSH = { .then = tile_pushed, .most = PRESS_MOST_TILE, .give = gives, .ready = give_ready, .no = push_no };
static void tile_cb(lv_event_t *e)
{
    lv_obj_t *t = lv_event_get_current_target(e);
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_SHORT_CLICKED) {   // (a finger on it moves nothing but the push's own giving: 30 Dec)
        if (lv_indev_get_scroll_obj(lv_indev_active())) return;   // a scroll, not a tap
        ui_haptic_tap();   // the usual tick, once
        s_open_us = esp_timer_get_time();
        int i = tile_at(t);
        if (i < 0) return;
        s_hold_full = s_thumb[i] != NULL;
        view_show(i);
        if (s_thumb[i] && !s_full) grow_from(t);
        s_hold_full = false;   // it grows into full screen from where it sat
    }
}
static void make_tiles(void)
{
    gallery_menu_drop();
    out_final("the grid is made again");
    slide_stop();
    for (int i = 0; i < s_tiles; i++) { drop_thumb(i); s_tile[i] = NULL; s_blank_at[i] = 0; }
    s_seen0 = 0;
    s_seen1 = GALLERY_MAX;   // (the first screen's tiles fill in as it opens: not a scroll's empty ones)
    s_blanks = s_blank_ms = 0;
    give_end();
    lv_obj_clean(s_grid);
    lock();
    int n = 0;
    for (int i = 0; i < s_n && n < GALLERY_MAX; i++) if (gallery_sample_id(s_items[i].id) == s_sample) s_tile_id[n++] = s_items[i].id;
    unlock();
    s_tiles = n;
    for (int i = 0; i < n; i++) {
        lv_obj_t *t = lv_image_create(s_grid);
        lv_obj_set_size(t, GALLERY_TILE, GALLERY_TILE);
        lv_obj_set_pos(t, gallery_tile_x(i), gallery_tile_y(i) - GALLERY_GRID_Y);
        lv_obj_set_style_bg_color(t, lv_color_hex(0x1C1C1E), 0);   // till its thumbnail comes
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(t, tile_cb, LV_EVENT_ALL, NULL);
        press_force_arm(t, &TILE_PUSH);
        if (item_anim(s_tile_id[i])) camplay_anim_badge(t, GALLERY_ANIM_BADGE, 8);   // it moves when opened
        s_tile[i] = t;
    }
    s_foot = NULL;
    if (n) {   // the scroll room under the last row
        lv_obj_t *pad = s_foot = lv_obj_create(s_grid);
        lv_obj_remove_style_all(pad);
        lv_obj_set_size(pad, 1, 60);
        lv_obj_set_pos(pad, 0, gallery_tile_y(n - 1) + GALLERY_TILE - GALLERY_GRID_Y);
        lv_obj_remove_flag(pad, LV_OBJ_FLAG_CLICKABLE);
    }
    if (n) lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    window_update();
}

// ---------------------------------------------------------------- push to delete (29 Dec; gallery_menu.h)
// A deleted drawing is only left out of the list for its 6 s: nothing on the card changes till then, so Undo is the list as it was
static EXT_RAM_BSS_ATTR struct {
    bool on, shut;                // shut: the grid has closed over its place; the tile and its pixels are kept here
    gitem_t it;
    lv_obj_t *tile;
    uint16_t *thumb;
    lv_image_dsc_t dsc;
    char home[24];                // it was on home: under this name
    bool seen, seen_open, call;   // it was "this", for an email or in a talk
} s_out;
static uint32_t s_menu_id;        // the drawing the card is of

static void list_put(const gitem_t *it)   // display lock held; in its order again
{
    lock();
    int i = 0;
    while (i < s_n && s_items[i].id > it->id) i++;
    if (s_n >= GALLERY_MAX && !s_sample) s_n--;
    if (i <= s_n) {
        memmove(s_items + i + 1, s_items + i, (s_n - i) * sizeof(s_items[0]));
        s_items[i] = *it;
        s_n++;
    }
    unlock();
}
static bool list_take(uint32_t id)
{
    bool got = false;
    lock();
    for (int i = 0; i < s_n && !got; i++) if (s_items[i].id == id) {
        s_out.it = s_items[i];
        memmove(s_items + i, s_items + i + 1, (s_n - i - 1) * sizeof(s_items[0]));
        s_n--;
        got = true;
    }
    s_out.seen = s_seen_id == id;
    s_out.seen_open = s_seen_open;
    s_out.call = s_seen_call == id;
    if (s_out.seen) { s_seen_id = 0; s_seen_open = false; }
    if (s_out.call) s_seen_call = 0;
    unlock();
    return got;
}
static void home_back(uint32_t id)   // it's on home: the last face again, now
{
    if (hd_id(sprites_pal(), NULL) != (long)id) return;
    if (!s_out.home[0]) strlcpy(s_out.home, sprites_pal(), sizeof(s_out.home));
    char face[24];
    strlcpy(face, sprites_face(), sizeof(face));   // (the drawing's own name: no face known)
    bool ok = !sprites_is_drawing(face) && sprites_set_pal(face);
    if (!ok && sprites_fallback_pal(face, sizeof(face))) ok = sprites_set_pal(face);
    use_log("gallery: the drawing on home was deleted: %s", ok ? "the last face again" : "NO face to go back to yet");
}
static void out_final(const char *why)
{
    if (!s_out.on) return;
    s_out.on = false;
    uint32_t id = s_out.it.id;
    gallery_undo_hide();
    if (s_out.shut) {
        if (s_out.tile) lv_obj_delete(s_out.tile);
        if (s_out.thumb) { lv_image_cache_drop(&s_out.dsc); heap_caps_free(s_out.thumb); }
    }
    s_out.tile = NULL;
    s_out.thumb = NULL;
    home_back(id);   // (if there was no room for the face before)
    lock();
    bool room = s_kills < (int)(sizeof(s_kill) / sizeof(s_kill[0]));
    if (room) s_kill[s_kills++] = id;
    unlock();
    use_log("gallery: drawing %u goes (%s)%s", (unsigned)id, why, room ? "" : ": NOT now, too many at once");
    if (s_task) xTaskNotifyGive(s_task);
}

// The tiles on the glass slide to their new places; the rest are simply there
#define SLIDE_MS   260
#define SLIDE_MOST ((GALLERY_HOLD_ROWS) * GALLERY_COLS)
static struct { lv_obj_t *t; int16_t x, y; } s_slide[SLIDE_MOST];
static int64_t s_slide_us;
static void slide_exec(void *o, int32_t v)
{
    (void)o;
    for (int k = 0; k < s_slides; k++) {
        lv_obj_set_style_translate_x(s_slide[k].t, s_slide[k].x * v / 256, 0);
        lv_obj_set_style_translate_y(s_slide[k].t, s_slide[k].y * v / 256, 0);
    }
}
static void slide_stop(void)
{
    lv_anim_delete(s_slide, slide_exec);
    slide_exec(NULL, 0);
    s_slides = 0;
}
static void slide_done(lv_anim_t *a)
{
    (void)a;
    int ms = (int)((esp_timer_get_time() - s_slide_us) / 1000);
    s_slides = 0;
    use_log("gallery: gap %.1f fps (%lu frames in %d ms)", ms > 0 ? s_slide_frames * 1000.0f / ms : 0.0f, (unsigned long)s_slide_frames, ms);
}
static void slide_note(void)   // where they are now
{
    slide_stop();
    int r0 = 0, r1 = -1;
    lv_obj_update_layout(s_grid);
    gallery_rows_seen(lv_obj_get_scroll_y(s_grid), 466, s_tiles, &r0, &r1);
    for (int i = LV_MAX(0, r0 - 1) * GALLERY_COLS; i < s_tiles && i / GALLERY_COLS <= r1 + 1 && s_slides < SLIDE_MOST; i++) {
        lv_area_t a;
        if (!s_tile[i] || s_tile[i] == s_out.tile) continue;
        lv_obj_get_coords(s_tile[i], &a);
        s_slide[s_slides].t = s_tile[i];
        s_slide[s_slides].x = (int16_t)a.x1;
        s_slide[s_slides++].y = (int16_t)a.y1;
    }
}
static void slide_go(void)     // ... and from there to where they belong
{
    lv_obj_update_layout(s_grid);
    lv_obj_readjust_scroll(s_grid, LV_ANIM_OFF);   // (the last row may be gone)
    for (int k = 0; k < s_slides; k++) {
        lv_area_t a;
        lv_obj_get_coords(s_slide[k].t, &a);
        s_slide[k].x -= (int16_t)a.x1;
        s_slide[k].y -= (int16_t)a.y1;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_slide);
    lv_anim_set_values(&a, 256, 0);
    lv_anim_set_duration(&a, SLIDE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, slide_exec);
    lv_anim_set_completed_cb(&a, slide_done);
    slide_exec(NULL, 256);
    s_slide_frames = 0;
    s_slide_us = esp_timer_get_time();
    lv_anim_start(&a);
}
static void tile_take(int to, int from)   // everything tile `from` is, at `to`
{
    s_tile[to] = s_tile[from];
    s_tile_id[to] = s_tile_id[from];
    s_blank_at[to] = s_blank_at[from];
    s_thumb[to] = s_thumb[from];
    s_tdsc[to] = s_tdsc[from];
    if (s_thumb[to]) { lv_image_cache_drop(&s_tdsc[from]); lv_image_set_src(s_tile[to], &s_tdsc[to]); }
}
static void tiles_placed(int i0)
{
    for (int i = i0; i < s_tiles; i++) lv_obj_set_pos(s_tile[i], gallery_tile_x(i), gallery_tile_y(i) - GALLERY_GRID_Y);
    if (s_foot) lv_obj_set_y(s_foot, s_tiles ? gallery_tile_y(s_tiles - 1) + GALLERY_TILE - GALLERY_GRID_Y : 0);
    if (s_tiles) lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
}
static bool tiles_whole(void)   // one whose file couldn't be read has no tile to move
{
    for (int i = 0; i < s_tiles; i++) if (!s_tile[i]) return false;
    return true;
}
static void tiles_again(void)   // then the grid is made anew, where it was
{
    int y = lv_obj_get_scroll_y(s_grid);
    make_tiles();
    lv_obj_update_layout(s_grid);
    lv_obj_scroll_to_y(s_grid, y, LV_ANIM_OFF);
    window_update();
}
static void tiles_close(void)   // over the deleted one's place
{
    int at = -1;
    for (int i = 0; i < s_tiles; i++) if (s_tile_id[i] == s_out.it.id) at = i;
    if (at < 0) return;
    if (!tiles_whole()) {
        bool on = s_out.on;
        s_out.on = false;         // (make_tiles would take this for its end)
        tiles_again();
        s_out.on = on;
        return;
    }
    s_out.tile = s_tile[at];
    slide_note();
    lv_obj_add_flag(s_out.tile, LV_OBJ_FLAG_HIDDEN);
    s_out.thumb = s_thumb[at];
    s_out.dsc = s_tdsc[at];
    if (s_out.thumb) { lv_image_cache_drop(&s_tdsc[at]); lv_image_set_src(s_out.tile, &s_out.dsc); }
    s_out.shut = true;
    for (int i = at; i + 1 < s_tiles; i++) tile_take(i, i + 1);
    s_tiles--;
    s_tile[s_tiles] = NULL;
    s_thumb[s_tiles] = NULL;
    s_blank_at[s_tiles] = 0;
    tiles_placed(at);
    slide_go();
    window_update();
}
static void tiles_open(void)   // Undo: it's back in its place
{
    if (!s_out.shut || !s_out.tile || !tiles_whole() || s_tiles >= GALLERY_MAX) { s_out.on = false; tiles_again(); return; }
    int at = gallery_place(s_tile_id, s_tiles, s_out.it.id);
    slide_note();
    for (int i = s_tiles; i > at; i--) tile_take(i, i - 1);
    s_tiles++;
    s_tile[at] = s_out.tile;
    s_tile_id[at] = s_out.it.id;
    s_blank_at[at] = 0;
    s_thumb[at] = s_out.thumb;
    s_tdsc[at] = s_out.dsc;
    if (s_thumb[at]) { lv_image_cache_drop(&s_out.dsc); lv_image_set_src(s_tile[at], &s_tdsc[at]); }
    lv_obj_remove_flag(s_tile[at], LV_OBJ_FLAG_HIDDEN);
    s_out.tile = NULL;
    s_out.thumb = NULL;
    tiles_placed(at);
    slide_go();
    window_update();
}
static void out_undo(void)
{
    if (!s_out.on) return;
    uint32_t id = s_out.it.id;
    list_put(&s_out.it);
    lock();
    if (s_out.seen && !s_seen_id) { s_seen_id = id; s_seen_open = false; s_seen_us = esp_timer_get_time(); }
    if (s_out.call && !s_seen_call) s_seen_call = id;
    unlock();
    bool home = s_out.home[0] && !sprites_is_drawing(sprites_pal()) && sprites_set_pal(s_out.home);
    tiles_open();
    s_out.on = false;
    use_log("gallery: drawing %u back (undo%s)", (unsigned)id, home ? ", on home too" : "");
}
static void out_over(void) { out_final("its 6 s are over"); }

static void menu_del(void)     // Delete was tapped, its card still there
{
    out_final("another was deleted");
    view_close();              // from an open drawing: onto the grid, where it was
    s_out.home[0] = 0;
    s_out.shut = false;
    s_out.tile = NULL;
    s_out.thumb = NULL;
    s_out.on = list_take(s_menu_id);
    if (!s_out.on) return;
    home_back(s_menu_id);
    for (int i = 0; i < s_tiles; i++) if (s_tile_id[i] == s_menu_id && s_tile[i]) lv_obj_add_flag(s_tile[i], LV_OBJ_FLAG_HIDDEN);
    use_log("gallery: drawing %u left out, 6 s to undo", (unsigned)s_menu_id);
}
static lv_obj_t *s_lifted;     // the tile whose drawing is the card
static void menu_gone(bool deleted)
{
    if (s_lifted && lv_obj_is_valid(s_lifted)) lv_obj_set_style_opa(s_lifted, LV_OPA_COVER, 0);
    s_lifted = NULL;
    lock();
    s_want_card = 0;
    unlock();
    lv_obj_remove_flag(s_title, LV_OBJ_FLAG_HIDDEN);
    if (!s_on) return;
    if (deleted && s_out.on) {
        tiles_close();
        gallery_undo_show(s_panel, out_undo, out_over);
        if (s_view) lv_obj_move_foreground(s_view);
    } else if (s_view) {
        if (s_full) anim_start();
    }
}
// What a finger rests on gives (press_force.h): a tile, or the open drawing, drawn smaller where it is from the picture it already has. Its card
// is made as the finger rests, so the pop has nothing left to make. Round a tile that's pushed the grid darkens in two steps
static lv_obj_t *s_give_t, *s_shade;      // the tile; for the open one, its image
static float s_give_size = 1;
static uint16_t *s_give_card;
static uint32_t s_give_id;
static int s_shade_n;
static int give_rest(void) { return s_view ? GALLERY_ROUND : GALLERY_TILE; }
static int give_side(void) { return (int)(give_rest() * s_give_size + 0.5f); }
static int64_t s_give_at, s_give_us;
static int s_give_n, s_give_in, s_give_in_ms;   // in: the frames of its way in
static const uint16_t *give_px(int *side)       // what it's drawn from: the open one's own (a moving one: the frame it shows now), or the thumbnail
{
    if (s_view) {
        *side = s_full ? (int)s_fdsc.header.w : 0;
        return s_playing ? camplay_frame(s_vimg, side) : s_cur >= 0 && s_cur < s_tiles && s_full_id == s_tile_id[s_cur] ? s_full : NULL;
    }
    const int i = s_give_t ? tile_at(s_give_t) : -1;
    *side = GALLERY_TILE;
    return i < 0 ? NULL : s_thumb[i];
}
static void give_draw(lv_event_t *e)
{
    lv_obj_t *t = lv_event_get_current_target_obj(e);
    lv_layer_t *l = lv_event_get_layer(e);
    int side = 0;
    if (t != s_give_t || !l || !l->draw_buf || l->color_format != LV_COLOR_FORMAT_RGB565 || s_give_size >= 1) return;
    const uint16_t *src = give_px(&side);
    if (!src || side <= 0) return;
    lv_event_stop_processing(e);
    const lv_area_t *o = &t->coords;
    lv_area_t c;
    if (!lv_area_intersect(&c, &l->_clip_area, o) || !lv_area_intersect(&c, &c, &l->buf_area) || !ui_layer_drain(l, "gallery")) return;
    const int64_t t0 = esp_timer_get_time();
    if (!s_give_n) s_give_at = t0;
    uint16_t *px = (uint16_t *)l->draw_buf->data;
    const int st = (int)l->draw_buf->header.stride / 2, w = give_side(), x = o->x1 + (lv_area_get_width(o) - w) / 2, y = o->y1 + (lv_area_get_height(o) - w) / 2;
    for (int v = c.y1; v <= c.y2; v++) memset(px + (size_t)(v - l->buf_area.y1) * st + (c.x1 - l->buf_area.x1), 0, (size_t)lv_area_get_width(&c) * 2);
    gallery_zoom(px, st, l->buf_area.x1, l->buf_area.y1, c.x1, c.y1, c.x2, c.y2, src, side, x, y, w, s_view ? w / 2 : LV_MIN(GALLERY_TILE - w, GALLERY_GIVE_R));   // (the open one: round, as the glass is)
    s_give_us += esp_timer_get_time() - t0;
    if (c.y2 != LV_MIN(o->y2, 465)) return;
    s_give_n++;
    const int ms = (int)((esp_timer_get_time() - s_give_at) / 1000);
    if (ms <= PRESS_EASE_MS) { s_give_in = s_give_n; s_give_in_ms = ms; }
}
static void shade_draw(lv_event_t *e)     // all but the tile
{
    lv_layer_t *l = lv_event_get_layer(e);
    lv_area_t c;
    if (!s_give_t || !l || !l->draw_buf || l->color_format != LV_COLOR_FORMAT_RGB565 || !lv_area_intersect(&c, &l->_clip_area, &l->buf_area)) return;
    if (!lv_area_intersect(&c, &c, &s_shade->coords) || !ui_layer_drain(l, "gallery")) return;
    const lv_area_t *o = &s_give_t->coords;
    for (int y = c.y1; y <= c.y2; y++) {
        uint16_t *p = (uint16_t *)l->draw_buf->data + (size_t)(y - l->buf_area.y1) * (l->draw_buf->header.stride / 2) - l->buf_area.x1;
        const bool row = y >= o->y1 && y <= o->y2;
        for (int x = c.x1; x <= c.x2; x++) {
            if (row && x == o->x1) { x = o->x2; continue; }
            p[x] -= s_shade_n > 1 ? p[x] >> 2 & 0x39E7 : p[x] >> 3 & 0x18E3;
        }
    }
}
static void give_end(void)
{
    if (s_give_t && s_give_n > 1)
        use_log("press: %s gave to %d of %d, in: %d frames in %d ms, all: %d in %d ms, drawn in %.1f ms each", s_view ? "the open drawing" : "a tile", give_side(), s_view ? GALLERY_ROUND : GALLERY_TILE,
                s_give_in, s_give_in_ms, s_give_n, (int)((esp_timer_get_time() - s_give_at) / 1000), s_give_us / 1000.0 / s_give_n);
    s_give_n = 0;
    s_give_us = 0;
    if (s_give_t) { lv_obj_remove_event_cb(s_give_t, give_draw); lv_obj_invalidate(s_give_t); }
    if (s_shade) { lv_obj_delete(s_shade); s_shade = NULL; }
    s_give_t = NULL;
    s_give_size = 1;
    s_shade_n = 0;
    heap_caps_free(s_give_card);
    s_give_card = NULL;
}
static const char *push_no(void) { return !s_on || gallery_menu_up() ? "a drawing's menu is up" : in_call() ? "a talk" : NULL; }
static void give_ready(lv_obj_t *t, bool on)
{
    give_end();
    if (!on || (s_view != NULL) != (t == s_view)) return;
    const int i = s_view ? s_cur : tile_at(t);
    if (i < 0 || i >= s_tiles) return;
    int side = 0;
    s_give_t = s_view ? s_vimg : t;
    const uint16_t *px = give_px(&side);
    if (!px || side <= 0) { s_give_t = NULL; return; }
    s_give_id = s_tile_id[i];
    s_give_card = psram_malloc_if_room(GALLERY_CARD * GALLERY_CARD * 2, PSRAM_ROOM_SPARE);
    if (s_give_card) gallery_card_make(s_give_card, px, side);
    lv_obj_add_event_cb(s_give_t, give_draw, (lv_event_code_t)(LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS), NULL);
}
static void gives(lv_obj_t *t, float size)
{
    if (!s_give_t || (s_view ? t != s_view : t != s_give_t)) return;
    const int was = give_side(), n = s_view || size > 0.92f ? 0 : size > 0.86f ? 1 : 2;   // (a light finger darkens nothing)
    s_give_size = size;
    if (give_side() != was) {
        if (was == give_rest()) { s_give_n = 0; s_give_us = 0; }   // (counted from its first step)
        lv_obj_invalidate(s_give_t);
    }
    if (n == s_shade_n) return;
    s_shade_n = n;
    if (n && !s_shade) {
        s_shade = lv_obj_create(s_panel);
        lv_obj_remove_style_all(s_shade);
        lv_obj_set_size(s_shade, 466, 466);
        lv_obj_remove_flag(s_shade, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(s_shade, shade_draw, LV_EVENT_DRAW_MAIN, NULL);
    }
    if (s_shade) { lv_obj_set_flag(s_shade, LV_OBJ_FLAG_HIDDEN, !n); lv_obj_invalidate(s_shade); }
}
static void menu_for(int i, bool open)
{
    if (open) { anim_stop(); home_mic_hide_now(); }   // (the frame on the glass stays as its picture)
    gallery_menu_t m = { .dark = open, .from = { 233, 233 }, .small = s_thumb[i] ? &s_tdsc[i] : NULL, .del = menu_del, .gone = menu_gone };
    const uint16_t *src = open && s_full && s_full_id == s_tile_id[i] ? s_full : s_thumb[i];
    const int side = src == s_full ? (int)s_fdsc.header.w : GALLERY_TILE;
    m.rest = open ? 466 : GALLERY_TILE;
    m.side = s_give_t ? give_side() : open ? GALLERY_ROUND : GALLERY_TILE;   // on from the size it has
    if (s_give_card && s_give_id == s_tile_id[i]) { m.card = s_give_card; s_give_card = NULL; }
    else {
        if (src) m.card = psram_malloc_if_room(GALLERY_CARD * GALLERY_CARD * 2, PSRAM_ROOM_SPARE);
        if (m.card) gallery_card_make(m.card, src, side);
    }
    give_end();
    if (!open) {
        lv_area_t a;
        lv_obj_get_coords(s_tile[i], &a);
        m.from = (lv_point_t){ (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2 };
        lv_obj_set_style_opa(s_lifted = s_tile[i], LV_OPA_TRANSP, 0);   // it's the card now
    }
    s_menu_id = s_tile_id[i];
    lv_obj_add_flag(s_title, LV_OBJ_FLAG_HIDDEN);
    gallery_menu_open(s_panel, &m);
    lock();
    s_want_card = side == GALLERY_TILE ? s_menu_id : 0;   // its thumbnail enlarged: the sharp one when it's read
    unlock();
    if (s_task) xTaskNotifyGive(s_task);
}
static bool tile_pushed(lv_obj_t *t, int how)
{
    (void)how;
    int i = tile_at(t);
    if (i < 0 || !s_on || s_view || gallery_menu_up() || in_call()) return false;
    menu_for(i, false);
    return true;
}
static bool view_pushed(lv_obj_t *o, int how)
{
    (void)o;
    (void)how;
    if (s_cur < 0 || s_cur >= s_tiles || !gallery_rest_id() || voicechat_bar_home() || in_call()) return false;
    menu_for(s_cur, true);
    return true;
}
static bool card_next(void)    // the worker: the pushed drawing's own picture, halved
{
    lock();
    uint32_t id = s_want_card;
    s_want_card = 0;
    unlock();
    if (!id || live_busy()) return false;
    uint16_t *px = gallery_picture(id), *card = px ? psram_malloc_if_room(GALLERY_CARD * GALLERY_CARD * 2, PSRAM_ROOM_SPARE) : NULL;
    if (card) gallery_card_make(card, px, GALLERY_GLASS);
    bigbuf_put(px);
    bsp_display_lock(-1);
    if (card && gallery_menu_up() && s_menu_id == id) { gallery_menu_card(card); card = NULL; }
    bsp_display_unlock();
    heap_caps_free(card);
    return true;
}
// The screen pass, on a made-up drawing only: its name begins "[TEST]", or it's the practice's own. "push", "push open" (the
// open one), "delete", "undo", "back"
bool gallery_test_push(const char *what)
{
    if (!strcmp(what, "undo")) return gallery_undo_tap();
    if (!strcmp(what, "back")) { bool up = gallery_menu_up(); gallery_menu_back(); return up; }
    int i = !strcmp(what, "push open") || s_view ? s_cur : -1;
    char nm[48];
    for (int k = 0; k < s_tiles && i < 0; k++)
        if (gallery_sample_id(s_tile_id[k]) || (gallery_name(s_tile_id[k], nm, sizeof(nm), NULL) && !strncmp(nm, "[TEST]", 6))) i = k;
    uint32_t id = !strcmp(what, "delete") ? s_menu_id : i >= 0 && i < s_tiles ? s_tile_id[i] : 0;
    if (!id || !(gallery_sample_id(id) || (gallery_name(id, nm, sizeof(nm), NULL) && !strncmp(nm, "[TEST]", 6)))) return false;
    if (!strcmp(what, "delete")) return gallery_menu_tap_delete();
    if (strncmp(what, "push", 4) || gallery_menu_up() || !s_tile[i]) return false;
    if (s_view) view_pushed(s_view, PRESS_PUSH);
    else tile_pushed(s_tile[i], PRESS_PUSH);
    return gallery_menu_up();
}

// ---------------------------------------------------------------- the worker
// One neighbour of the open drawing decoded full size, if one is missing and there's room (the pal's frames are lent
// while it's open): true if it did one. Only while nothing moves the strip, so a swipe never waits on a decode.
static bool nb_next(void)
{
    bsp_display_lock(-1);
    int cur = s_cur, k = -1, i = -1;
    uint32_t id = 0;
    if (s_view && cur >= 0 && s_full && !s_paging && !s_growing && !s_playing && !in_call())
        for (int j = 0; j < 2 && k < 0; j++) {
            int n = j == 0 ? cur - 1 : cur + 1;
            if (n >= 0 && n < s_tiles && s_nb_id[j] != s_tile_id[n]) { k = j; i = n; id = s_tile_id[n]; }
        }
    bsp_display_unlock();
    if (k < 0) return false;
    // only at the glass's size, shown 1:1 (23 Dec: 352 px sides, scaled every frame, swiped at 6 fps); no room
    // while the pal's frames are still going: asked again shortly, not given up on (8:09: "no room, largest 256 KB")
    size_t big = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    int side = gallery_full_side(heap_caps_get_free_size(MALLOC_CAP_SPIRAM), big) == GALLERY_GLASS ? GALLERY_GLASS : 0;
    if (!side && s_pal_lent && !sprites_frames_released()) return false;
    uint16_t *px = NULL;
    bool ok = false;
    int64_t t0 = esp_timer_get_time();
    if (side) {
        char p[64];
        int n = 0;
        path(p, sizeof(p), id, ".jpg");
        px = heap_caps_aligned_alloc(16, (size_t)side * side * 2, MALLOC_CAP_SPIRAM);   // the picture first, then its file
        uint8_t *jpg = px ? read_all(p, &n, JPEG_MAX) : NULL;
        ok = jpg && camplay_decode_scaled(jpg, n, px, side);
        heap_caps_free(jpg);
    }
    bsp_display_lock(-1);
    bool still = s_on && s_view && s_cur == cur && i < s_tiles && s_tile_id[i] == id && !s_paging;
    if (still && ok) {
        nb_drop(k);
        s_nb[k] = px;
        s_nbdsc[k] = px_dsc(px, side);
        s_nb_id[k] = id;
        px = NULL;
        use_log("gallery: %s ready in %d ms (%d px)", k ? "older" : "newer", (int)((esp_timer_get_time() - t0) / 1000), side);
    } else if (still) {
        s_nb_id[k] = id;   // (no room or no decode: its thumbnail stands in, not asked again for this one)
        use_log("gallery: %s not ready (%s, PSRAM largest %u KB)", k ? "older" : "newer", side ? "no decode" : "no room",
                (unsigned)(big / 1024));
    }
    bsp_display_unlock();
    heap_caps_free(px);
    return still;
}
// The first page before the app is up (31 Dec: the slide's picture had the title and empty tiles, the first thumbnail was read
// only after it). A finger landing on the drawer's Gallery tile has the worker read them, ~15 ms each, some 200 ms before the
// tap is one; gallery_shown puts them in the tiles, so they are in that picture. All of it is dropped once the finger moves, is
// up without a tap, or holds (the wiggle): the worker looks before each read. Only the room the slide's picture doesn't need
#define EARLY_MS   400      // LVGL's long press
#define EARLY_MOVE 10       // ... and its scroll limit, px
static EXT_RAM_BSS_ATTR struct { uint32_t id; uint16_t *px; } s_early[GALLERY_FIRST];   // display lock, as all of these
static int s_early_n;       // looked at so far
static bool s_early_on;
static lv_indev_t *s_early_in;
static lv_point_t s_early_p;
static uint32_t s_early_at;
static void early_drop(void)
{
    s_early_on = false;
    for (int i = 0; i < GALLERY_FIRST; i++) { heap_caps_free(s_early[i].px); s_early[i].px = NULL; }
    s_early_n = 0;
}
static bool early_bind(uint32_t id, uint16_t *px)   // to its tile, if that waits for it
{
    for (int i = 0; i < s_tiles && i <= s_w1; i++)
        if (s_tile_id[i] == id && s_tile[i] && !s_thumb[i]) { bind_thumb(i, px); return true; }
    return false;
}
static void early_take(void)   // the app is up, its tiles made
{
    if (!s_early_on) return;
    int n = 0;
    for (int i = 0; i < s_early_n; i++)
        if (s_early[i].px && early_bind(s_early[i].id, s_early[i].px)) { s_early[i].px = NULL; n++; }
    use_log("gallery: %d tiles there as it opens, read in the %d ms since the finger landed", n, (int)(ms_now() - s_early_at));
    early_drop();   // (one that found no tile)
}
static bool early_wanted(void)
{
    if (!s_early_on) return false;
    lv_point_t p;
    lv_indev_get_point(s_early_in, &p);
    if (lv_indev_get_state(s_early_in) == LV_INDEV_STATE_PRESSED && !lv_indev_get_scroll_obj(s_early_in) && !live_busy() &&
        LV_ABS(p.x - s_early_p.x) < EARLY_MOVE && LV_ABS(p.y - s_early_p.y) < EARLY_MOVE && ms_now() - s_early_at < EARLY_MS) return true;
    early_drop();
    return false;
}
static bool early_next(void)   // the worker: one more; false: no finger waits for any
{
    uint32_t id = 0;
    bsp_display_lock(-1);
    bool on = early_wanted();
    int at = s_early_n;
    if (on && at < GALLERY_FIRST) {
        lock();
        for (int i = 0, k = 0; i < s_n && !id; i++) if (gallery_sample_id(s_items[i].id) == s_sample && k++ == at) id = s_items[i].id;
        unlock();
    }
    bsp_display_unlock();
    if (!on) return false;
    if (!id) { card_buf_free(); ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20)); return true; }
    card_buf_get();
    char p[64];
    path(p, sizeof(p), id, ".thm");
    uint16_t *px = thumb_read(p);   // (none yet: made once the app is up, a decode is too long for this)
    bool room = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= UI_SLIDE_ONE_KB * 1024;
    if (!room) { heap_caps_free(px); px = NULL; }
    bsp_display_lock(-1);
    if (s_early_on) {
        s_early[at].id = id;
        s_early[at].px = px;
        s_early_n = room ? at + 1 : GALLERY_FIRST;
        px = NULL;
    } else if (px && s_on && early_bind(id, px)) px = NULL;   // it opened meanwhile
    bsp_display_unlock();
    heap_caps_free(px);
    return true;
}
static void worker(void *arg)
{
    (void)arg;
    call_mem_watch(CALL_MEM_GALLERY, true);
again:;
    lock();
    bool indexed = s_indexed;
    unlock();
    if (!indexed) build_index();
    bsp_display_lock(-1);
    if (s_on && s_grid && (!indexed || !s_tiles)) make_tiles();   // (else gallery_shown made them, some with their thumbnails)
    bsp_display_unlock();
    while (early_next()) { }
    while (s_on) {
        kills();
        lock();
        uint32_t full = s_want_full;
        int w0 = s_w0, w1 = s_w1;
        unlock();
        if (full || s_view || live_busy()) card_buf_free();   // theirs first
        if (full && !live_busy()) {   // the open one first (in a call its thumbnail stands in: read once the call is over)
            int n = 0;
            char p[64];
            path(p, sizeof(p), full, ".jpg");
            // the glass's own size when there's a piece for it (22 Dec: swiping down was jerky): shown
            // 1:1, moved by the finger without a scale every frame; else Messages' size, scaled as before
            // Alerts' made-ahead picture (~434 KB, remade on home later) goes first (26 Dec: the first open after
            // boot ran PSRAM dry, largest 49 KB, and drawing 20 showed no frame), as the camera player's still does
            watch_warm_free();
            for (int t = 0; t < 10 && s_pal_lent && !sprites_frames_released(); t++) vTaskDelay(pdMS_TO_TICKS(40));   // its room first
            // the grow's own 424 KB picture goes first:
            // its size was chosen while the grow still held it, so one 560 KB block gave 352 px
            // (largest 288 KB), 464 fitting 100 ms later; grow_done frees it on the LVGL side, the thumbnail standing in
            int gw = 0;
            for (; gw < GALLERY_GROW_WAIT_MS / 20 && s_gbuf; gw++) vTaskDelay(pdMS_TO_TICKS(20));   // a cap: then as before
            size_t big, room_free;
            bigbuf_room(&room_free, &big);   // a free frame block counts (26 Dec: the face's, lent while Gallery covers it)
            int side = gallery_full_side(room_free, big);
            // the picture first, then its file (as draw.c): the JPEG's few dozen KB never split the block it needs
            uint16_t *px = bigbuf_get((size_t)side * side * 2, false);
            if (!px && side == GALLERY_GLASS) px = bigbuf_get((size_t)(side = GALLERY_FULL) * side * 2, false);
            uint8_t *jpg = px ? read_all(p, &n, JPEG_MAX) : NULL;
            if (px && !jpg && n == READ_NO_ROOM) {   // the file's few dozen KB found no room beside the picture (27 Dec
                bigbuf_put(px);                      // 16:56): the file first this time, then the smaller picture if it fits
                px = NULL;
                n = 0;
                jpg = read_all(p, &n, JPEG_MAX);
                side = GALLERY_FULL;
                if (jpg) px = bigbuf_get_if_room((size_t)side * side * 2, PSRAM_ROOM_SPARE);
                if (jpg && px) use_log("gallery: drawing %u at %d px, the file read first (PSRAM largest %u KB)", (unsigned)full, side,
                                       (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
                if (!px) { heap_caps_free(jpg); jpg = NULL; }
            }
            bool ok = jpg && camplay_decode_scaled(jpg, n, px, side);
            heap_caps_free(jpg);
            bsp_display_lock(-1);
            lock();
            bool still = s_on && s_want_full == full && s_view;
            if (still) s_want_full = 0;
            unlock();
            if (still && ok) {
                if (s_full) { lv_image_set_src(s_vimg, NULL); lv_image_cache_drop(&s_fdsc); bigbuf_put(s_full); }
                s_full = px;
                s_full_id = full;
                px = NULL;
                s_fdsc = px_dsc(s_full, side);
                lv_anim_delete(s_vimg, grow_exec);   // (a grow still going: done)
                if (s_growing) { s_growing = false; grow_free(); }
                if (!s_dragging) {   // (a finger on it: it stays where the finger has it)
                    lv_obj_set_style_translate_x(s_vimg, 0, 0);
                    lv_obj_set_style_translate_y(s_vimg, 0, 0);
                }
                lv_image_set_src(s_vimg, &s_fdsc);
                lv_image_set_scale(s_vimg, px_scale(side));
                if (!s_dragging && !s_paging) anim_start();
                if (s_open_us) {
                    use_log("gallery: full screen in %d ms (%d KB, %d px; largest %u KB, after the grow's picture %d ms%s)",
                            (int)((esp_timer_get_time() - s_open_us) / 1000), n / 1024, side, (unsigned)(big / 1024), gw * 20,
                            s_gbuf ? ", still held" : "");
                    s_open_us = 0;
                }
            } else if (still) {
                lock();
                s_want_full = 0;
                unlock();
                use_log("gallery: drawing %u didn't open (%s, PSRAM largest %u KB)", (unsigned)full,
                        !px ? "no room" : !jpg ? (n == READ_NO_ROOM ? "no room for its file" : "no file") : "no decode",
                        (unsigned)(big / 1024));
            } else {
                use_log("gallery: drawing %u's full picture let go (%s)", (unsigned)full,
                        !s_on ? "Gallery not shown" : !s_view ? "its view closed" : "another was asked for");
            }
            bsp_display_unlock();
            bigbuf_put(px);
            continue;
        }
        if (card_next()) continue;
        if (nb_next()) continue;   // the open one's neighbours, full size, before any more tiles
        int want = -1, away = 99;   // the tile nearest the glass without its pixels
        uint32_t id = 0;
        bsp_display_lock(-1);
        if (s_on && s_tiles && s_ahead != ahead_rows()) {   // a call began or ended: more rows, or fewer
            window_update();
            bsp_display_unlock();
            continue;
        }
        for (int i = w0; i <= w1 && i < s_tiles; i++) {
            int a = gallery_rows_away(i, s_seen0, s_seen1);
            if (!s_thumb[i] && s_tile[i] && a < away) { want = i; id = s_tile_id[i]; away = a; }
        }
        // further on than the next row: only while nothing moves (a card read can hold a frame up) and with room to spare
        if (want >= 0 && away > 1 && (grid_moving() || heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < GALLERY_AHEAD_FREE)) want = -1;
        bsp_display_unlock();
        if (want < 0) { card_buf_free(); ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500)); continue; }
        if (!s_view && !live_busy()) card_buf_get();
        uint16_t *px = thumb_get(id);
        bsp_display_lock(-1);
        lock();
        bool keep = s_on && px && want < s_tiles && s_tile[want] && s_tile_id[want] == id && !s_thumb[want] &&
                    ((want >= s_w0 && want <= s_w1) || want == s_cur);
        unlock();
        if (keep) {
            bind_thumb(want, px);
            if (s_blank_at[want]) {
                int late = (int)(ms_now() - s_blank_at[want]);
                s_blank_at[want] = 0;
                if (late > s_blank_ms) s_blank_ms = late;
            }
            if (want == s_cur && !s_full) {   // the open one's placeholder came after it opened
                lv_image_set_src(s_vimg, &s_tdsc[want]);
                lv_image_set_scale(s_vimg, 256 * 466 / GALLERY_TILE);
            }
            px = NULL;
        } else if (!px && want < s_tiles && s_tile[want] && s_tile_id[want] == id) {
            lv_obj_remove_event_cb(s_tile[want], tile_cb);   // no picture: never asked again this time
            s_tile[want] = NULL;
        }
        bsp_display_unlock();
        heap_caps_free(px);
    }
    card_buf_free();
    kills();   // (closed with one just deleted)
    bsp_display_lock(-1);
    bool more = s_on || s_early_on;   // opened, or a finger on its tile, since
    if (!more) s_task = NULL;
    bsp_display_unlock();
    if (more) goto again;
    call_mem_watch(CALL_MEM_GALLERY, false);
    vTaskDeleteWithCaps(NULL);
}

static void worker_start(void)   // display lock held
{
    if (s_task) { xTaskNotifyGive(s_task); return; }
    if (xTaskCreatePinnedToCoreWithCaps(worker, "gallery", 8192, NULL, 3, &s_task, 1, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_task = NULL;
        ESP_LOGW(TAG, "no task");
    }
}
void gallery_early(void)
{
    if (s_on || s_early_on || in_call() || draw_busy() || !storage_ready() || !(s_early_in = lv_indev_active())) return;
    if (!s_mu) s_mu = xSemaphoreCreateMutex();
    lv_indev_get_point(s_early_in, &s_early_p);
    s_early_at = ms_now();
    s_early_on = true;
    worker_start();
}

void gallery_build(lv_obj_t *panel)
{
    if (!s_mu) s_mu = xSemaphoreCreateMutex();
    s_panel = panel;
    s_grid = lv_obj_create(panel);
    lv_obj_remove_style_all(s_grid);
    lv_obj_set_pos(s_grid, 0, GALLERY_GRID_Y);
    lv_obj_set_size(s_grid, 466, GALLERY_GRID_H);
    lv_obj_set_ext_click_area(s_grid, GALLERY_GRID_Y);   // a finger that starts on the title still scrolls it
    lv_obj_add_flag(s_grid, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM);
    lv_obj_set_scroll_dir(s_grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_grid, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(s_grid, grid_scroll_cb, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(s_grid, grid_scroll_end_cb, LV_EVENT_SCROLL_END, NULL);
    ui_meas_scroll(s_grid, "gallery scroll");   // tear meter (27 Dec)
    // the title on the panel's black, and a short fade (black to clear) the grid slides under
    lv_obj_t *fade = lv_obj_create(panel);
    lv_obj_remove_style_all(fade);
    lv_obj_set_pos(fade, 0, GALLERY_GRID_Y);
    lv_obj_set_size(fade, 466, GALLERY_TOP - GALLERY_GRID_Y);   // black at the title's bottom, clear by the first row
    lv_obj_set_style_bg_color(fade, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_color(fade, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_dir(fade, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(fade, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_opa(fade, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(fade, LV_OPA_COVER, 0);
    lv_obj_remove_flag(fade, LV_OBJ_FLAG_CLICKABLE);
    _Static_assert(GALLERY_TITLE_Y == UI_SHEET_TOP, "the title sits where every sheet's does");
    lv_obj_t *t = s_title = lv_label_create(panel);
    lv_obj_set_style_text_font(t, &inter_semibold_26, 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_label_set_text(t, "Gallery");
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, UI_SHEET_TOP);   // under the grab bar, as every sheet's title
    s_empty = lv_label_create(panel);
    lv_obj_set_style_text_font(s_empty, &inter_regular_22, 0);
    lv_obj_set_style_text_color(s_empty, lv_color_hex(0x8E8E93), 0);
    lv_obj_set_style_text_align(s_empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(s_empty, 320);
    lv_label_set_text(s_empty, "No drawings yet.\nAsk Puffs to draw something.");
    lv_obj_center(s_empty);
    lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
}

void gallery_shown(void)
{
    if (!s_grid) return;
    s_on = true;
    lv_obj_scroll_to_y(s_grid, 0, LV_ANIM_OFF);   // newest first, from the top
    lock();
    bool indexed = s_indexed;
    unlock();
    if (indexed) make_tiles();   // (else the worker makes them once the SD card is read)
    early_take();
    worker_start();
    mem_note("gallery open");   // What Gallery takes, and whether it gives it all back
}

void gallery_hidden(void)
{
    out_final("Gallery closed");   // (before s_on: the worker's last look finds it)
    slide_stop();
    s_on = false;
    gallery_menu_drop();   // nothing deleted
    give_end();
    arena_lend(SPR_LEND_GALLERY, false);   // the panel's hold (nav.c panel_opened): back, unless another holds
    view_close();
    for (int i = 0; i < s_tiles; i++) drop_thumb(i);
    lock();
    s_w0 = 0;
    s_w1 = -1;
    unlock();
    if (s_task) xTaskNotifyGive(s_task);
    mem_note("gallery closed");   // once, with everything given back
}

void gallery_freed(void)   // after gallery_hidden: its pictures are back, its task is on its way out and finds no tiles
{
    GONE(s_panel); GONE(s_grid); GONE(s_title); GONE(s_foot); GONE(s_empty); GONE(s_view); GONE(s_vimg); GONE(s_dots);
    GONE(s_pill); GONE(s_plabel); GONE(s_ptime); GONE(s_tile); GONE(s_side); GONE(s_slide); GONE(s_lifted); GONE(s_give_t);
    GONE(s_shade);
    s_tiles = 0;
}

// The screen pass (22 Dec): the newest drawing opened as a tap opens it (the grow), and closed; no touch, nothing changed
bool gallery_test_open(void) { return gallery_test_open_kind(true); }
bool gallery_test_open_kind(bool moving)
{
    if (s_tiles <= 0 || !s_tile[0]) return false;
    // an animated drawing first, as a tap opens it, so each pass proves one plays
    int i = 0;
    for (int k = 0; k < s_tiles; k++) if (s_tile[k] && item_anim(s_tile_id[k]) == moving) { i = k; break; }
    s_hold_full = s_thumb[i] != NULL;
    view_show(i);
    if (s_thumb[i] && !s_full) grow_from(s_tile[i]);
    s_hold_full = false;
    use_log("gallery: the screen pass opens drawing %u (%s; thumbnail %s, %s, Gallery %s)", (unsigned)s_tile_id[i],
            item_anim(s_tile_id[i]) ? "animated" : "still", s_thumb[i] ? "ready" : "not ready",
            s_growing ? "growing" : s_full ? "full picture there" : "full picture asked for", s_on ? "shown" : "not shown");
    return true;
}
bool gallery_back(void)
{
    bsp_display_lock(-1);
    bool up = gallery_menu_up();
    gallery_menu_back();
    bsp_display_unlock();
    return up;
}
void gallery_test_close(void) { view_close(); ui_meas_for("gallery close", 300); }   // (at once: no motion of its own)

// The talk practice's own two drawings (gallery_talk.c), made from the drawing test's sample by draw.c: while it runs the
// Gallery shows these and none of the real ones, so no screenshot of it has one; nothing else lists them. off: gone, and
// "this" is what it was. Any task but LVGL's, no lock
bool gallery_sample(bool on)
{
    static uint32_t was_id;
    static bool was_open;
    static int64_t was_us;
    if (!storage_ready()) return false;
    lock();
    bool indexed = s_indexed;
    unlock();
    if (!indexed) build_index();
    char p[64];
    if (on && (!gallery_file(GALLERY_SAMPLE_STILL, false, p, sizeof(p)) || !gallery_file(GALLERY_SAMPLE_MOVING, false, p, sizeof(p)))) return false;
    lock();
    int k = 0;
    for (int i = 0; i < s_n; i++) if (!gallery_sample_id(s_items[i].id)) { if (k != i) s_items[k] = s_items[i]; k++; }
    s_n = k;
    if (on) {
        memmove(s_items + 2, s_items, s_n * sizeof(s_items[0]));
        s_items[0] = (gitem_t){ .id = GALLERY_SAMPLE_STILL, .name = "Practice" };
        s_items[1] = (gitem_t){ .id = GALLERY_SAMPLE_MOVING, .name = "Practice, moving", .anim = true };
        s_n += 2;
        if (!s_sample) { was_id = s_seen_id; was_open = s_seen_open; was_us = s_seen_us; }
    } else if (s_sample) {
        if (gallery_sample_id(s_seen_id)) { s_seen_id = was_id; s_seen_open = was_open; s_seen_us = was_us; }
        if (gallery_sample_id(s_seen_call)) s_seen_call = 0;
    }
    s_sample = on;
    unlock();
    bsp_display_lock(-1);
    if (s_on && s_grid) { view_close(); make_tiles(); }
    bsp_display_unlock();
    if (!on) sample_files_gone();
    return true;
}
