// gallery.c: the Gallery app (gallery.h). Files on the SD card, a worker task for every read and decode, LVGL
// only binds what's ready. Pixels are held for the tiles in view and one row more each way (gallery_window), and
// for the one drawing open full screen; all of it goes when the app closes.
#include "gallery.h"
#include "gallery_logic.h"
#include "camplay.h"
#include "storage.h"
#include "ui_press.h"
#include "use_log.h"
#include "wallclock.h"
#include "ui_status.h"
#include "ui_motion_curve.h"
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

static const char *TAG = "gallery";
#define GDIR      STORAGE_ROOT "/puffs/gallery"
#define DRAWDIR   STORAGE_ROOT "/puffs/draw"
#define IMPORTED  GDIR "/.imported"     // the drawings from before the app came in once
#define JPEG_MAX  (900 * 1024)          // (draw.c's DRAW_RAM_MAX is about this)
#define PILL_MS   2000

typedef struct { uint32_t id; int64_t at; char name[48]; } gitem_t;
static EXT_RAM_BSS_ATTR gitem_t s_items[GALLERY_MAX];   // newest first
static int s_n;
static bool s_indexed;
static uint32_t s_next_id = 1;
static SemaphoreHandle_t s_mu;          // s_items, s_n, s_next_id, the worker's asks

// LVGL's side (display lock)
static lv_obj_t *s_panel, *s_grid, *s_empty, *s_view, *s_vimg, *s_dots, *s_pill, *s_plabel;
static EXT_RAM_BSS_ATTR lv_obj_t *s_tile[GALLERY_MAX];
static EXT_RAM_BSS_ATTR uint16_t *s_thumb[GALLERY_MAX];
static EXT_RAM_BSS_ATTR lv_image_dsc_t s_tdsc[GALLERY_MAX];
static EXT_RAM_BSS_ATTR uint32_t s_tile_id[GALLERY_MAX];
static int s_tiles;                     // tiles made (== s_n at the time)
static uint16_t *s_full;                // the open drawing's pixels
static lv_image_dsc_t s_fdsc;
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
static uint8_t *read_all(const char *p, int *n, int max)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    long len = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t *b = len > 0 && len <= max && fseek(f, 0, SEEK_SET) == 0 ? heap_caps_malloc(len, MALLOC_CAP_SPIRAM) : NULL;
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
    static EXT_RAM_BSS_ATTR gitem_t tmp[GALLERY_MAX * 2];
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
}

bool gallery_add(const char *jpg_path, const char *name)
{
    if (!storage_ready() || !jpg_path) return false;
    lock();
    bool indexed = s_indexed;
    unlock();
    if (!indexed) build_index();   // (the first drawing since boot: the numbers go on from the SD card's)
    int n = 0;
    uint8_t *jpg = read_all(jpg_path, &n, JPEG_MAX);
    if (!jpg) return false;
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
    return ok;
}

// ---------------------------------------------------------------- LVGL (display lock held)
static void make_tiles(void);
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
// The grow (owner, 22 Dec 7:33 PM: "expand animation in gallery needs to be smoother"): the full picture's decode waited
// for nothing and ran beside it, and the thumbnail was scaled smooth every frame. Now: nearest-pixel scaling while it moves
// (the smooth one again on its last frame), and the decode starts once it has landed. Frames counted: "gallery: grow".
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
    lv_anim_delete(s_pill, NULL);
    s_growing = false;   // (a grow going goes with the image)
    s_dragging = false;
    lv_obj_delete(s_view);   // its image, dots and pill with it
    s_view = s_vimg = s_dots = s_pill = s_plabel = NULL;
    if (s_full) { lv_image_cache_drop(&s_fdsc); heap_caps_free(s_full); s_full = NULL; }
    int was = s_cur;
    s_cur = -1;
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
static void shrink_done(lv_anim_t *a) { (void)a; view_close(); }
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
    s_drag_from.x = lv_obj_get_style_translate_x(s_vimg, 0);
    s_drag_from.y = lv_obj_get_style_translate_y(s_vimg, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_vimg);
    lv_anim_set_duration(&a, DRAG_SETTLE_MS);
    lv_obj_t *t = s_cur >= 0 && s_cur < s_tiles ? s_tile[s_cur] : NULL;
    if (s_drag_from.y > DRAG_CLOSE_PX && t && s_thumb[s_cur]) {   // into its tile: its thumbnail, the same picture, shrinks there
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
        shrink_exec(s_vimg, 0);
    } else if (s_drag_from.y > DRAG_CLOSE_PX) {
        view_close();
        return;
    } else {
        lv_anim_set_values(&a, 256, 0);
        lv_anim_set_exec_cb(&a, back_exec);
    }
    lv_anim_start(&a);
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
        if (!s_dragging) {
            if (dy < DRAG_START_PX || LV_ABS(dx) > dy || s_growing) return;   // down, mostly: else a swipe or a tap
            s_dragging = s_dragged = true;
            s_drag_down = p;   // (no jump: it follows from here)
            dx = dy = 0;
            s_drag_frames = 0;
            s_drag_us = esp_timer_get_time();
            lv_anim_delete(s_vimg, NULL);
            lv_anim_delete(s_pill, NULL);
            lv_obj_set_style_opa(s_pill, LV_OPA_TRANSP, 0);
        }
        lv_obj_set_style_translate_x(s_vimg, dx, 0);
        lv_obj_set_style_translate_y(s_vimg, dy, 0);
        return;
    }
    if ((c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) && s_dragging) { drag_release(); return; }
    if (c == LV_EVENT_SHORT_CLICKED) { if (!s_dragged) view_close(); return; }
    if (c != LV_EVENT_GESTURE || s_dragged) return;
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
    lv_indev_wait_release(lv_indev_active());
    if (d == LV_DIR_TOP) view_close();
    else if (d == LV_DIR_LEFT && s_cur + 1 < s_tiles) view_show(s_cur + 1);   // older
    else if (d == LV_DIR_RIGHT && s_cur > 0) view_show(s_cur - 1);           // newer
}
static void view_dots(void)
{
    lv_obj_clean(s_dots);
    int f = 0, k = 0;
    gallery_dots(s_tiles, s_cur, &f, &k);
    for (int i = f; i < f + k; i++) {
        lv_obj_t *d = lv_obj_create(s_dots);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 8, 8);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(d, i == s_cur ? LV_OPA_COVER : LV_OPA_40, 0);
        lv_obj_set_style_bg_color(d, lv_color_white(), 0);
    }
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
        s_dots = lv_obj_create(s_view);
        lv_obj_remove_style_all(s_dots);
        lv_obj_set_size(s_dots, LV_SIZE_CONTENT, 8);
        lv_obj_set_flex_flow(s_dots, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(s_dots, 6, 0);
        lv_obj_align(s_dots, LV_ALIGN_TOP_MID, 0, 34);
        s_pill = lv_obj_create(s_view);
        lv_obj_remove_style_all(s_pill);
        lv_obj_set_size(s_pill, LV_SIZE_CONTENT, 44);
        lv_obj_set_style_pad_hor(s_pill, 20, 0);
        lv_obj_set_style_radius(s_pill, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(s_pill, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(s_pill, LV_OPA_60, 0);
        lv_obj_align(s_pill, LV_ALIGN_BOTTOM_MID, 0, -40);
        s_plabel = lv_label_create(s_pill);
        lv_obj_set_style_text_font(s_plabel, &inter_regular_22, 0);
        lv_obj_set_style_text_color(s_plabel, lv_color_white(), 0);
        lv_label_set_long_mode(s_plabel, LV_LABEL_LONG_DOT);
        lv_obj_set_style_max_width(s_plabel, 320, 0);
        lv_obj_center(s_plabel);
    }
    int was = s_cur;
    s_cur = i;
    if (was >= 0 && was != i) window_update();   // (the one left may be off the grid's window)
    if (s_full) { lv_image_set_src(s_vimg, NULL); lv_image_cache_drop(&s_fdsc); heap_caps_free(s_full); s_full = NULL; }
    lv_anim_delete(s_vimg, grow_exec);   // (no grow_done then: settled here)
    s_growing = false;
    lv_image_set_antialias(s_vimg, true);
    lv_obj_set_style_translate_x(s_vimg, 0, 0);
    lv_obj_set_style_translate_y(s_vimg, 0, 0);
    if (s_thumb[i]) {   // its thumbnail scaled up at once (3x): never black
        lv_image_set_src(s_vimg, &s_tdsc[i]);
        lv_image_set_scale(s_vimg, 256 * 466 / GALLERY_TILE);
    } else lv_image_set_src(s_vimg, NULL);
    view_dots();
    lock();
    gitem_t it = { 0 };
    for (int k = 0; k < s_n; k++) if (s_items[k].id == s_tile_id[i]) it = s_items[k];
    s_want_full = s_tile_id[i];
    unlock();
    char when[40] = "", line[110];
    if (it.at > 0) gallery_when((time_t)it.at, time(NULL), when, sizeof(when));
    snprintf(line, sizeof(line), "%s%s%s", it.name[0] ? it.name : "Drawing", when[0] ? " \xC2\xB7 " : "", when);
    lv_label_set_text(s_plabel, line);
    lv_anim_delete(s_pill, NULL);
    lv_obj_set_style_opa(s_pill, LV_OPA_COVER, 0);
    lv_timer_t *t = lv_timer_create(pill_fade_cb, PILL_MS, NULL);
    lv_timer_set_repeat_count(t, 1);
    if (s_task && !s_growing) xTaskNotifyGive(s_task);   // (growing: its end asks for the full picture, grow_done)
}

static void grow_exec(void *o, int32_t v)   // v 0..256: from the tile (1:1, where it sat) to the whole glass
{
    lv_obj_t *im = o;
    int32_t dx = (int32_t)(intptr_t)lv_obj_get_user_data(im);
    int32_t to = 256 * 466 / GALLERY_TILE;
    lv_image_set_scale(im, 256 + (to - 256) * v / 256);
    lv_obj_set_style_translate_x(im, (int16_t)(dx >> 16) * (256 - v) / 256, 0);
    lv_obj_set_style_translate_y(im, (int16_t)(dx & 0xFFFF) * (256 - v) / 256, 0);
}
static void grow_done(lv_anim_t *a)
{
    (void)a;
    s_growing = false;
    lv_image_set_antialias(s_vimg, true);   // at rest: smooth
    int ms = (int)((esp_timer_get_time() - s_grow_us) / 1000);
    use_log("gallery: grow %.1f fps (%lu frames in %d ms)", ms > 0 ? s_grow_frames * 1000.0f / ms : 0.0f, (unsigned long)s_grow_frames, ms);
    if (s_task) xTaskNotifyGive(s_task);   // now the full picture
}
static void grow_frame_cb(lv_event_t *e) { (void)e; if (s_growing) s_grow_frames++; if (s_dragging) s_drag_frames++; }
static void grow_from(lv_obj_t *tile)
{
    s_growing = true;
    s_grow_frames = 0;
    s_grow_us = esp_timer_get_time();
    lv_image_set_antialias(s_vimg, false);   // nearest pixel while it moves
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
        view_show(i);
        if (s_thumb[i] && !s_full) grow_from(t);   // it grows into full screen from where it sat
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
            uint8_t *jpg = read_all(p, &n, JPEG_MAX);
            // the glass's own size when there's a piece for it (22 Dec 8:47 PM: "swiping down ... super janky"): shown
            // 1:1, moved by the finger without a scale every frame; else Messages' size, scaled as before
            int side = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= (size_t)GALLERY_GLASS * GALLERY_GLASS * 2 + 64 * 1024
                           ? GALLERY_GLASS : GALLERY_FULL;
            uint16_t *px = jpg ? heap_caps_aligned_alloc(16, (size_t)side * side * 2, MALLOC_CAP_SPIRAM) : NULL;
            if (!px && jpg && side == GALLERY_GLASS) px = heap_caps_aligned_alloc(16, (size_t)(side = GALLERY_FULL) * side * 2, MALLOC_CAP_SPIRAM);
            bool ok = px && camplay_decode_scaled(jpg, n, px, side);
            heap_caps_free(jpg);
            bsp_display_lock(-1);
            lock();
            bool still = s_on && s_want_full == full && s_view;
            if (still) s_want_full = 0;
            unlock();
            if (still && ok) {
                s_full = px;
                px = NULL;
                s_fdsc = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                                                       .w = side, .h = side, .stride = side * 2 },
                                           .data_size = (uint32_t)side * side * 2, .data = (const uint8_t *)s_full };
                lv_anim_delete(s_vimg, grow_exec);   // (a grow still going: done)
                if (!s_dragging) {   // (a finger on it: it stays where the finger has it)
                    lv_obj_set_style_translate_x(s_vimg, 0, 0);
                    lv_obj_set_style_translate_y(s_vimg, 0, 0);
                }
                lv_image_set_src(s_vimg, &s_fdsc);
                lv_image_set_scale(s_vimg, 256 * 466 / side);
                if (s_open_us) {
                    use_log("gallery: full screen in %d ms (%d KB, %d px)", (int)((esp_timer_get_time() - s_open_us) / 1000), n / 1024, side);
                    s_open_us = 0;
                }
            } else if (still) {
                lock();
                s_want_full = 0;
                unlock();
                use_log("gallery: drawing %u didn't open (%s)", (unsigned)full, px ? "no decode" : "no room");
            }
            bsp_display_unlock();
            heap_caps_free(px);
            continue;
        }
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
}

void gallery_hidden(void)
{
    s_on = false;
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
    view_show(0);
    if (s_thumb[0] && !s_full) grow_from(s_tile[0]);
    return true;
}
void gallery_test_close(void) { view_close(); }
