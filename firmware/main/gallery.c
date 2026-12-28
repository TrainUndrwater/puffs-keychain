// gallery.c: the Gallery app (gallery.h). Files on the SD card, a worker task for every read and decode, LVGL
// only binds what's ready. Pixels are held for the tiles in view and one row more each way (gallery_window), and
// for the one drawing open full screen; all of it goes when the app closes.
#include "mem_note.h"
#include "gallery.h"
#include "gallery_logic.h"
#include "camplay.h"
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
#include "ui_carousel.h"
#include "sprites.h"
#include "arena.h"   // arena_lend: the face's frame blocks lent while an app covers home (logged)
#include "watch.h"   // watch_warm_free: Alerts' made-ahead picture gives way to a drawing
#include "psram_top.h"   // psram_malloc_if_room: no failed asks when PSRAM is short (27 Dec 16:56)
#include "bigbuf.h"   // the two frame blocks (26 Dec): the grow, the open picture, the player's pair
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "cJSON.h"
#include "bsp/esp-bsp.h"
#include "misc/cache/instance/lv_image_cache.h"

LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_regular_22);
LV_FONT_DECLARE(inter_semibold_16);

static const char *TAG = "gallery";
#define GDIR      STORAGE_ROOT "/puffs/gallery"
#define DRAWDIR   STORAGE_ROOT "/puffs/draw"
#define IMPORTED  GDIR "/.imported"     // the drawings from before the app came in once
#define JPEG_MAX  (900 * 1024)          // (draw.c's DRAW_RAM_MAX is about this)
#define PILL_MS   2000

typedef struct { uint32_t id; int64_t at; char name[48]; bool anim; } gitem_t;   // anim: its frames in a<id>/ (draw_anim.h)
static EXT_RAM_BSS_ATTR gitem_t s_items[GALLERY_MAX];   // newest first
static int s_n;
static bool s_indexed;
static uint32_t s_next_id = 1;
static SemaphoreHandle_t s_mu;          // s_items, s_n, s_next_id, the worker's asks

// LVGL's side (display lock)
#define CAP_TEXT_W 248   // the caption's words: with its padding it stays inside the round glass at its height
#define CAP_PAD_X  18
#define CAP_PAD_Y  10
#define CAP_BOTTOM 56    // its bottom this far above the screen's
static lv_obj_t *s_panel, *s_grid, *s_empty, *s_view, *s_vimg, *s_dots, *s_pill, *s_plabel, *s_ptime;
static EXT_RAM_BSS_ATTR lv_obj_t *s_tile[GALLERY_MAX];
static EXT_RAM_BSS_ATTR uint16_t *s_thumb[GALLERY_MAX];
static EXT_RAM_BSS_ATTR lv_image_dsc_t s_tdsc[GALLERY_MAX];
static EXT_RAM_BSS_ATTR uint32_t s_tile_id[GALLERY_MAX];
static int s_tiles;                     // tiles made (== s_n at the time)
static uint16_t *s_full;                // the open drawing's pixels
static lv_image_dsc_t s_fdsc;
static uint32_t s_full_id;              // whose pixels s_full holds
// Its neighbours, decoded full size once it has landed (23 Dec 7:35 AM: "Swiping left and right in the gallery is
// super janky": 4-6 fps, each side a thumbnail scaled 3x every frame). [0] newer (left), [1] older (right): a swipe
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
static TaskHandle_t s_task;

static void lock(void) { if (!s_mu) s_mu = xSemaphoreCreateMutex(); xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }
static void path(char *p, size_t n, uint32_t id, const char *ext) { snprintf(p, n, GDIR "/%08u%s", (unsigned)id, ext); }

// ---------------------------------------------------------------- files (any task but LVGL's)
#define READ_NO_ROOM (-2)   // read_all's *n when the file is there but PSRAM had no piece for it
static uint8_t *read_all(const char *p, int *n, int max)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    long len = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    // only with room for it (27 Dec 16:56: 18 failed asks, the last 47 KB, and "no file" said for no room)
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
// a tile's thumbnail: its .thm, else made now from its JPEG and saved (once: the drawings from before the app)
static uint16_t *thumb_get(uint32_t id)
{
    char p[64];
    path(p, sizeof(p), id, ".thm");
    int n = 0;
    uint16_t *px = (uint16_t *)read_all(p, &n, GALLERY_THUMB_BYTES);
    if (px && n == GALLERY_THUMB_BYTES) return px;
    heap_caps_free(px);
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
static void build_index(void)
{
    if (!storage_ready()) return;
    mkdir(STORAGE_ROOT "/puffs", 0775);
    mkdir(GDIR, 0775);
    uint32_t top = 0;
    DIR *d = opendir(GDIR);
    struct dirent *e;
    while (d && (e = readdir(d))) { long v = gallery_id_of(e->d_name, ".jpg"); if (v > (long)top) top = (uint32_t)v; }
    if (d) closedir(d);
    lock();
    if (s_next_id <= top) s_next_id = top + 1;
    unlock();
    import_old();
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
void gallery_seen(uint32_t id, bool open)
{
    if (!id) return;
    lock();
    if (open || id == s_seen_id) { s_seen_id = id; s_seen_open = open; s_seen_us = esp_timer_get_time(); }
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
    for (int i = 0; i < s_n && i < most; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "id", s_items[i].id);
        cJSON_AddStringToObject(o, "name", s_items[i].name);
        if (now && s_items[i].at) cJSON_AddNumberToObject(o, "ago", (double)(now - s_items[i].at));
        cJSON_AddBoolToObject(o, "anim", s_items[i].anim);
        cJSON_AddItemToArray(a, o);
    }
    if (s_seen_id) {
        cJSON_AddNumberToObject(r, "seen", s_seen_id);
        cJSON_AddNumberToObject(r, "seen_ago", s_seen_open ? 0 : (double)((esp_timer_get_time() - s_seen_us) / 1000000));
    }
    unlock();
    return r;
}
bool gallery_file(uint32_t id, bool gif, char *p, size_t n)
{
    struct stat st;
    if (gif) snprintf(p, n, GDIR "/a%08u/" DRAW_ANIM_GIF, (unsigned)id);
    else path(p, n, id, ".jpg");
    return storage_ready() && stat(p, &st) == 0 && st.st_size > 0;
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
        if (s_n == GALLERY_MAX) s_n--;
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
static void anim_start(void)
{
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
    camplay_start(s_vimg, clip, CAMPLAY_FULL, &s_fdsc, 0);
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
}
static void drop_thumb(int i)
{
    if (!s_thumb[i]) return;
    if (s_tile[i]) lv_image_set_src(s_tile[i], NULL);
    lv_image_cache_drop(&s_tdsc[i]);
    heap_caps_free(s_thumb[i]);
    s_thumb[i] = NULL;
}
static void window_update(void)   // the tiles that keep pixels: in view, and a row more each way
{
    if (!s_grid || !s_tiles) return;
    int w0 = 0, w1 = -1;
    gallery_window(lv_obj_get_scroll_y(s_grid), 466, s_tiles, &w0, &w1);
    for (int i = 0; i < s_tiles; i++) if ((i < w0 || i > w1) && i != s_cur) drop_thumb(i);
    lock();
    s_w0 = w0;
    s_w1 = w1;
    unlock();
    if (s_task) xTaskNotifyGive(s_task);
    mem_note("gallery closed");
}
static void grid_scroll_cb(lv_event_t *e) { (void)e; window_update(); }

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
// The grow (owner, 22 Dec 7:33 PM: "expand animation in gallery needs to be smoother"): the full picture's decode waited
// for nothing and ran beside it, and the thumbnail was scaled smooth every frame. Now: nearest-pixel scaling while it moves
// (the smooth one again on its last frame), and the decode starts once it has landed. Frames counted: "gallery: grow".
static lv_obj_t *s_side[2];   // full screen's neighbours while paging: [0] newer (left), [1] older (right)
static bool s_paging;
static bool s_hold_full;   // a grow is about to start: the full picture waits for its landing (grow_done)
static uint16_t *volatile s_gbuf;   // the grow's one full-screen picture, drawn by hand each frame (no LVGL scaling)
static lv_image_dsc_t s_gdsc;
static lv_area_t s_grect;
static ui_drag_t s_pg, s_dg;   // the sideways pager's finger, and the swipe down's
static float s_pg_x;   // the strip's x (page i at -i * UI_PAGER_W), the spring's
static uint32_t s_pg_frames;
static int64_t s_pg_us;
static bool s_growing, s_dragging, s_dragged;   // s_dragged: this press moved it (no tap after)
static lv_point_t s_drag_down, s_drag_from, s_drag_to;
static uint32_t s_drag_frames;
static int64_t s_drag_us;
static uint32_t s_grow_frames;
static int64_t s_grow_us;
static void grow_exec(void *o, int32_t v);
static void view_close(void)
{
    if (!s_view) return;
    anim_stop();
    lv_anim_delete(s_pill, NULL);
    s_growing = false;   // (a grow going goes with the image)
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
    if (was >= 0 && was < s_tiles) gallery_seen(s_tile_id[was], false);
    lock();
    s_want_full = 0;
    unlock();
    if (was >= 0) window_update();
}
// Swipe down to put it back (22 Dec 8:47 PM: "swiping down on an expanded gallery image is super janky"): the picture
// follows the finger 1:1 (moved, never scaled while it follows; the background holds still), then on letting go it
// eases back into its tile, or springs back full screen if it hadn't gone far. Frames counted: "gallery: drag".
#define DRAG_START_PX 10
#define DRAG_CLOSE_PX 90
#define DRAG_SETTLE_MS 280
static void shrink_exec(void *o, int32_t v)   // v 0..256: from where the finger left it (full size) into its tile
{
    lv_obj_t *im = o;
    float k = ui_motion_ease(v / 256.0f);
    int32_t to = 256 * 466 / GALLERY_TILE;
    lv_image_set_scale(im, (uint32_t)(to + (256 - to) * k));
    lv_obj_set_style_translate_x(im, (int32_t)(s_drag_from.x + (s_drag_to.x - s_drag_from.x) * k), 0);
    lv_obj_set_style_translate_y(im, (int32_t)(s_drag_from.y + (s_drag_to.y - s_drag_from.y) * k), 0);
}
static void shrink_done(lv_anim_t *a) { (void)a; ui_meas_end("gallery shrink"); view_close(); }
static void back_exec(void *o, int32_t v)   // v 256..0: back to the middle
{
    float k = 1.0f - ui_motion_ease(1.0f - v / 256.0f);
    lv_obj_set_style_translate_x(o, (int32_t)(s_drag_from.x * k), 0);
    lv_obj_set_style_translate_y(o, (int32_t)(s_drag_from.y * k), 0);
}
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
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_vimg);
    lv_anim_set_duration(&a, DRAG_SETTLE_MS);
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
        lv_anim_set_values(&a, 0, 256);
        lv_anim_set_exec_cb(&a, shrink_exec);
        lv_anim_set_completed_cb(&a, shrink_done);
        ui_meas_begin("gallery shrink");
        shrink_exec(s_vimg, 0);
    } else if (close) {
        view_close();
        return;
    } else {
        lv_anim_set_values(&a, 256, 0);
        lv_anim_set_exec_cb(&a, back_exec);
    }
    lv_anim_start(&a);
}
// Side to side on the shared swipe (owner, 22 Dec 10:29 PM: "the same swipe technology as like music ... the drag
// follows my finger"): ui_drag 1:1, the neighbour beside it from its thumbnail (never black), the ends stretch on the
// shared band, a flick or half a page turns it on the shared curve. Frames counted: "gallery: page".
static void page_put(int32_t off)
{
    lv_obj_set_style_translate_x(s_vimg, off, 0);
    if (s_side[0]) lv_obj_set_style_translate_x(s_side[0], off - UI_PAGER_W, 0);
    if (s_side[1]) lv_obj_set_style_translate_x(s_side[1], off + UI_PAGER_W, 0);
}
static lv_obj_t *side_make(int i, int at)
{
    if (i < 0 || i >= s_tiles) return NULL;
    int k = i < s_cur ? 0 : 1;
    bool full = s_nb[k] && s_nb_id[k] == s_tile_id[i];
    if (!full && !s_thumb[i]) return NULL;
    lv_obj_t *im = lv_image_create(s_view);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_antialias(im, false);   // nearest pixel while it moves
    if (full) {   // decoded once when the open one landed: moved 1:1, never scaled
        lv_image_set_src(im, &s_nbdsc[k]);
        lv_image_set_scale(im, px_scale(s_nbdsc[k].header.w));
    } else {   // not ready yet: its thumbnail, scaled (the slow way)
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
}
// On the shared carousel (owner, 23 Dec 8:10 AM: "it snaps back to where I was dragging from and then displays the
// full screen image ... the same carousel paradigm as the music switcher"; the settle ran to the wrong side, then the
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
    use_log("gallery: page %.1f fps (%lu frames in %d ms; finger %.1f fps, settle %.1f fps; sides %s/%s, %s)",
            ms > 0 ? s_pg_frames * 1000.0f / ms : 0.0f, (unsigned long)s_pg_frames, ms,
            s_pg_held_ms > 0 ? s_pg_held_frames * 1000.0f / s_pg_held_ms : 0.0f, sm > 0 ? sf * 1000.0f / sm : 0.0f,
            s_nb[0] ? "full" : "thumb", s_nb[1] ? "full" : "thumb", to == s_cur ? "back" : "turned");
    if (to != s_cur && to >= 0 && to < s_tiles) view_show(to);   // (the strip is already there: no jump)
    else page_put(0);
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
            if (LV_ABS(dx) >= DRAG_START_PX && LV_ABS(dx) > LV_ABS(dy) && !s_growing && lv_anim_get(s_vimg, NULL) == NULL) {
                page_begin(p);   // sideways: the next or the last one follows the finger
                return;
            }
            if (dy < DRAG_START_PX || LV_ABS(dx) > dy || s_growing) return;   // down, mostly: else a swipe or a tap
            s_dragging = s_dragged = true;
            s_drag_down = p;   // (no jump: it follows from here)
            ui_drag_begin(&s_dg, p.y);
            dx = dy = 0;
            s_drag_frames = 0;
            s_drag_us = esp_timer_get_time();
            ui_meas_begin("gallery drag");
            lv_anim_delete(s_vimg, NULL);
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
    if (c == LV_EVENT_SHORT_CLICKED) { if (!s_dragged) view_close(); return; }
    if (c != LV_EVENT_GESTURE || s_dragged) return;
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
    lv_indev_wait_release(lv_indev_active());
    if (d == LV_DIR_TOP) view_close();   // (sideways is the pager's: page_begin)
}
static void view_dots(void)   // the shared dots (ui_pager: small dots, the one you're on a long pill), a window of them
{
    int f = 0, k = 0;
    gallery_dots(s_tiles, s_cur, &f, &k);
    if (s_dots) lv_obj_delete(s_dots);
    s_dots = ui_dots_create(s_view, k);
    // where every pager's dots sit, at the bottom of the glass (23 Dec 7:35 AM: "The carousel progress bubbles should
    // be at the bottom of the screen"), under the caption (its bottom CAP_BOTTOM up)
    ui_dots_set(s_dots, s_cur - f);
}
static void grow_frame_cb(lv_event_t *e);
static void view_show(int i)   // the drawing i full screen: its thumbnail scaled up at once, its full picture when decoded
{
    if (i < 0 || i >= s_tiles) return;
    if (!s_view) {
        s_view = lv_obj_create(s_panel);
        lv_obj_remove_style_all(s_view);
        lv_obj_set_size(s_view, 466, 466);
        lv_obj_set_style_bg_color(s_view, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(s_view, LV_OPA_COVER, 0);
        lv_obj_add_flag(s_view, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(s_view, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(s_view, view_event_cb, LV_EVENT_ALL, NULL);
        static bool hooked;   // frames counted for the grow and the drag
        if (!hooked) { lv_display_add_event_cb(lv_display_get_default(), grow_frame_cb, LV_EVENT_RENDER_READY, NULL); hooked = true; }
        s_vimg = lv_image_create(s_view);
        lv_obj_remove_flag(s_vimg, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_center(s_vimg);
        s_pal_lent = sprites_active();   // the pal is covered: its frames make room (its own hold, 26 Dec)
        if (s_pal_lent) arena_lend(SPR_LEND_GVIEW, true);
        s_pill = lv_obj_create(s_view);
        lv_obj_remove_style_all(s_pill);
        // The caption sizes to its words (22 Dec 10:28 PM: "the caption is being cut off, there's a height restriction"):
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
    gallery_seen(s_tile_id[i], true);
    if (was >= 0 && was != i) window_update();   // (the one left may be off the grid's window)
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
static void grow_frame_cb(lv_event_t *e) { (void)e; if (s_growing) s_grow_frames++; if (s_dragging) s_drag_frames++; if (s_paging) s_pg_frames++; }
static void grow_from(lv_obj_t *tile)
{
    s_growing = true;
    s_grow_frames = 0;
    s_grow_us = esp_timer_get_time();
    ui_meas_begin("gallery grow");
    lv_image_set_antialias(s_vimg, false);   // nearest pixel while it moves
    // (black: the view's own colour) a frame block, the face's lent ones first; only with room (27 Dec 16:56: PSRAM's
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
static void tile_cb(lv_event_t *e)
{
    lv_obj_t *t = lv_event_get_current_target(e);
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) {   // the dip: 92%, a 3 px white ring, rounded
        lv_obj_set_style_transform_scale(t, 236, 0);
        lv_obj_set_style_outline_width(t, 3, 0);
        lv_obj_set_style_radius(t, 18, 0);
        return;
    }
    if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        lv_obj_set_style_transform_scale(t, 256, 0);
        lv_obj_set_style_outline_width(t, 0, 0);
        lv_obj_set_style_radius(t, 0, 0);
        return;
    }
    if (c == LV_EVENT_SHORT_CLICKED) {
        if (lv_indev_get_scroll_obj(lv_indev_active())) return;   // a scroll, not a tap
        ui_haptic_tap();   // the usual tick, once
        s_open_us = esp_timer_get_time();
        int i = (int)(intptr_t)lv_event_get_user_data(e);
        s_hold_full = s_thumb[i] != NULL;
        view_show(i);
        if (s_thumb[i] && !s_full) grow_from(t);
        s_hold_full = false;   // it grows into full screen from where it sat
    }
}
static void make_tiles(void)
{
    for (int i = 0; i < s_tiles; i++) { drop_thumb(i); s_tile[i] = NULL; }
    lv_obj_clean(s_grid);
    lock();
    int n = s_n;
    for (int i = 0; i < n; i++) s_tile_id[i] = s_items[i].id;
    unlock();
    s_tiles = n;
    for (int i = 0; i < n; i++) {
        lv_obj_t *t = lv_image_create(s_grid);
        lv_obj_set_size(t, GALLERY_TILE, GALLERY_TILE);
        lv_obj_set_pos(t, gallery_tile_x(i), gallery_tile_y(i));
        lv_obj_set_style_bg_color(t, lv_color_hex(0x1C1C1E), 0);   // till its thumbnail comes
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_set_style_outline_color(t, lv_color_white(), 0);
        lv_obj_set_style_outline_pad(t, 0, 0);
        lv_obj_set_style_transform_pivot_x(t, GALLERY_TILE / 2, 0);
        lv_obj_set_style_transform_pivot_y(t, GALLERY_TILE / 2, 0);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(t, tile_cb, LV_EVENT_ALL, (void *)(intptr_t)i);
        if (item_anim(s_tile_id[i])) camplay_anim_badge(t, GALLERY_ANIM_BADGE, 8);   // it moves when opened
        s_tile[i] = t;
    }
    if (n) {   // the scroll room under the last row
        lv_obj_t *pad = lv_obj_create(s_grid);
        lv_obj_remove_style_all(pad);
        lv_obj_set_size(pad, 1, 60);
        lv_obj_set_pos(pad, 0, gallery_tile_y(n - 1) + GALLERY_TILE);
        lv_obj_remove_flag(pad, LV_OBJ_FLAG_CLICKABLE);
    }
    if (n) lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    window_update();
}

// ---------------------------------------------------------------- the worker
// One neighbour of the open drawing decoded full size, if one is missing and there's room (the pal's frames are lent
// while it's open): true if it did one. Only while nothing moves the strip, so a swipe never waits on a decode.
static bool nb_next(void)
{
    bsp_display_lock(-1);
    int cur = s_cur, k = -1, i = -1;
    uint32_t id = 0;
    if (s_view && cur >= 0 && s_full && !s_paging && !s_growing && !s_playing)
        for (int j = 0; j < 2 && k < 0; j++) {
            int n = j == 0 ? cur - 1 : cur + 1;
            if (n >= 0 && n < s_tiles && s_nb_id[j] != s_tile_id[n]) { k = j; i = n; id = s_tile_id[n]; }
        }
    bsp_display_unlock();
    if (k < 0) return false;
    // only at the glass's size, shown 1:1 (23 Dec 8:09 AM: 352 px sides, scaled every frame, swiped at 6 fps); no room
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
static void worker(void *arg)
{
    (void)arg;
    lock();
    bool indexed = s_indexed;
    unlock();
    if (!indexed) build_index();
    bsp_display_lock(-1);
    if (s_on && s_grid) make_tiles();
    bsp_display_unlock();
    while (s_on) {
        lock();
        uint32_t full = s_want_full;
        int w0 = s_w0, w1 = s_w1;
        unlock();
        if (full) {   // the open one first
            int n = 0;
            char p[64];
            path(p, sizeof(p), full, ".jpg");
            // the glass's own size when there's a piece for it (22 Dec 8:47 PM: "swiping down ... super janky"): shown
            // 1:1, moved by the finger without a scale every frame; else Messages' size, scaled as before
            // Alerts' made-ahead picture (~434 KB, remade on home later) goes first (26 Dec 10:15: the first open after
            // boot ran PSRAM dry, largest 49 KB, and drawing 20 showed no frame), as the camera player's still does
            watch_warm_free();
            for (int t = 0; t < 10 && s_pal_lent && !sprites_frames_released(); t++) vTaskDelay(pdMS_TO_TICKS(40));   // its room first
            // the grow's own 424 KB picture goes first
            // : its size was chosen while the grow still held it, so one 560 KB block gave 352 px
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
        if (nb_next()) continue;   // the open one's neighbours, full size, before any more tiles
        int want = -1;   // the first tile in the window without its pixels
        uint32_t id = 0;
        bsp_display_lock(-1);
        for (int i = w0; i <= w1 && i < s_tiles; i++) if (!s_thumb[i] && s_tile[i]) { want = i; id = s_tile_id[i]; break; }
        bsp_display_unlock();
        if (want < 0) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500)); continue; }
        uint16_t *px = thumb_get(id);
        bsp_display_lock(-1);
        lock();
        bool keep = s_on && px && want < s_tiles && s_tile[want] && s_tile_id[want] == id && !s_thumb[want] &&
                    ((want >= s_w0 && want <= s_w1) || want == s_cur);
        unlock();
        if (keep) {
            bind_thumb(want, px);
            if (want == s_cur && !s_full) {   // the open one's placeholder came after it opened
                lv_image_set_src(s_vimg, &s_tdsc[want]);
                lv_image_set_scale(s_vimg, 256 * 466 / GALLERY_TILE);
            }
            px = NULL;
        } else if (!px && want < s_tiles && s_tile[want]) {
            lv_obj_remove_event_cb(s_tile[want], tile_cb);   // no picture: never asked again this time
            s_tile[want] = NULL;
        }
        bsp_display_unlock();
        heap_caps_free(px);
    }
    s_task = NULL;
    vTaskDeleteWithCaps(NULL);
}

void gallery_build(lv_obj_t *panel)
{
    if (!s_mu) s_mu = xSemaphoreCreateMutex();
    s_panel = panel;
    s_grid = lv_obj_create(panel);
    lv_obj_remove_style_all(s_grid);
    lv_obj_set_size(s_grid, 466, 466);
    lv_obj_add_flag(s_grid, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM);
    lv_obj_set_scroll_dir(s_grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_grid, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(s_grid, grid_scroll_cb, LV_EVENT_SCROLL, NULL);
    ui_meas_scroll(s_grid, "gallery scroll");   // tear meter (27 Dec)
    // the title over a top fade (black to clear), the grid scrolling under it
    lv_obj_t *fade = lv_obj_create(panel);
    lv_obj_remove_style_all(fade);
    lv_obj_set_size(fade, 466, GALLERY_TOP);   // solid to the title's bottom, clear by the first row: tiles slide under it
    lv_obj_set_style_bg_color(fade, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_color(fade, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_dir(fade, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(fade, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_opa(fade, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_main_stop(fade, 255 * (GALLERY_TITLE_Y + GALLERY_TITLE_H) / GALLERY_TOP, 0);
    lv_obj_set_style_bg_opa(fade, LV_OPA_COVER, 0);
    lv_obj_remove_flag(fade, LV_OBJ_FLAG_CLICKABLE);
    _Static_assert(GALLERY_TITLE_Y == UI_SHEET_TOP, "the title sits where every sheet's does");
    lv_obj_t *t = lv_label_create(panel);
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
    if (!s_task && xTaskCreatePinnedToCoreWithCaps(worker, "gallery", 8192, NULL, 3, &s_task, 1, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_task = NULL;
        ESP_LOGW(TAG, "no task");
    }
    mem_note("gallery open");   // What Gallery takes, and whether it gives it all back
}

void gallery_hidden(void)
{
    s_on = false;
    arena_lend(SPR_LEND_GALLERY, false);   // the panel's hold (nav.c panel_opened): back, unless another holds
    view_close();
    for (int i = 0; i < s_tiles; i++) drop_thumb(i);
    lock();
    s_w0 = 0;
    s_w1 = -1;
    unlock();
    if (s_task) xTaskNotifyGive(s_task);
}

// The screen pass (22 Dec): the newest drawing opened as a tap opens it (the grow), and closed; no touch, nothing changed
bool gallery_test_open(void)
{
    if (s_tiles <= 0 || !s_tile[0]) return false;
    // an animated drawing first, as a tap opens it, so each pass proves one plays
    int i = 0;
    for (int k = 0; k < s_tiles; k++) if (s_tile[k] && item_anim(s_tile_id[k])) { i = k; break; }
    s_hold_full = s_thumb[i] != NULL;
    view_show(i);
    if (s_thumb[i] && !s_full) grow_from(s_tile[i]);
    s_hold_full = false;
    use_log("gallery: the screen pass opens drawing %u (%s; thumbnail %s, %s, Gallery %s)", (unsigned)s_tile_id[i],
            item_anim(s_tile_id[i]) ? "animated" : "still", s_thumb[i] ? "ready" : "not ready",
            s_growing ? "growing" : s_full ? "full picture there" : "full picture asked for", s_on ? "shown" : "not shown");
    return true;
}
void gallery_test_close(void) { view_close(); ui_meas_for("gallery close", 300); }   // (at once: no motion of its own)
