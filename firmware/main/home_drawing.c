// See home_drawing.h.
#include "home_drawing.h"
#include "home_drawing_logic.h"
#include "home_picker.h"
#include "bigbuf.h"
#include "camplay.h"
#include "clip8.h"
#include "clip8_logic.h"
#include "draw.h"
#include "gallery.h"
#include "gallery_logic.h"
#include "gif_logic.h"
#include "live.h"
#include "psram_top.h"
#include "sprites.h"
#include "storage.h"
#include "sync.h"
#include "talk.h"
#include "use_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "bsp/esp-bsp.h"
#include "lvgl.h"
#include <stdatomic.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ROOT STORAGE_ROOT "/puffs/sprites"
#define GDIR STORAGE_ROOT "/puffs/gallery"
#define PIECE 8192

static bool put(void *ctx, const void *p, size_t n) { return clip8_out_put(ctx, p, n); }
static void file_of(const char *name, const char *leaf, char *p, size_t n) { snprintf(p, n, ROOT "/%.12s/%s", name, leaf); }
static bool made(const char *name)
{
    char p[80];
    struct stat st;
    file_of(name, "idle.bin", p, sizeof(p));
    return stat(p, &st) == 0 && st.st_size > 1000;
}
bool home_drawing_there(const char *name)
{
    long id = hd_id(name, NULL);
    char p[96];
    return id > 0 && gallery_file((uint32_t)id, false, p, sizeof(p));
}
static void folder_gone(const char *name)
{
    char p[80];
    file_of(name, "idle.bin", p, sizeof(p));
    unlink(p);
    file_of(name, "idle.part", p, sizeof(p));
    unlink(p);
    snprintf(p, sizeof(p), ROOT "/%.12s", name);
    rmdir(p);
}
static void tidy(uint32_t keep)   // the copies made for other drawings go (only names hd_name makes; never the one on home)
{
    char old[6][12];
    int n = 0;
    DIR *d = opendir(ROOT);
    struct dirent *e;
    while (d && (e = readdir(d)) && n < 6) {
        long id = hd_id(e->d_name, NULL);
        if (id > 0 && (uint32_t)id != keep && strcmp(e->d_name, sprites_pal()) && !(e->d_name[1] == 'm' && home_drawing_there(e->d_name))) strlcpy(old[n++], e->d_name, sizeof(old[0]));
    }
    if (d) closedir(d);
    for (int i = 0; i < n; i++) folder_gone(old[i]);
}
void home_drawing_forget(uint32_t id)
{
    char nm[12];
    for (int moving = 0; moving < 2; moving++) {
        hd_name(id, moving, nm, sizeof(nm));
        if (strcmp(nm, sprites_pal())) folder_gone(nm);
    }
    home_drawing_due();   // (one the player still held: with the next tidy)
}
static bool open_out(clip8_out_t *o, const char *name)
{
    char p[80];
    snprintf(p, sizeof(p), ROOT "/%.12s", name);
    mkdir(p, 0775);
    file_of(name, "idle.part", p, sizeof(p));
    return clip8_out_open(o, p);
}
static bool close_out(clip8_out_t *o, const char *name, bool ok)   // whole, it takes its name; else it goes
{
    char p[80], to[80];
    ok = clip8_out_close(o) && ok;
    clip8_out_free(o);
    file_of(name, "idle.part", p, sizeof(p));
    file_of(name, "idle.bin", to, sizeof(to));
    if (ok) { unlink(to); ok = rename(p, to) == 0; }
    if (!ok) unlink(p);
    return ok;
}

bool home_drawing_make(uint32_t id, const uint16_t *px, char *name, size_t n)
{
    hd_name(id, true, name, n);
    if (made(name)) return true;
    hd_name(id, false, name, n);
    if (made(name)) return true;
    tidy(id);
    int64_t t0 = esp_timer_get_time();
    uint16_t *own = px ? NULL : gallery_picture(id);
    if (own) px = own;
    int64_t t1 = esp_timer_get_time();
    clip8_out_t o = { .fd = -1 };
    bool ok = px && open_out(&o, name) && hd_head(put, &o, 1, HD_STILL_MS, NULL) && hd_frame(put, &o, px, false);
    ok = close_out(&o, name, ok);
    bigbuf_put(own);
    use_log("home drawing: made for home in %d ms (opened %d, written %d)%s", (int)((esp_timer_get_time() - t0) / 1000), (int)((t1 - t0) / 1000),
            (int)((esp_timer_get_time() - t1) / 1000), ok ? "" : px ? ": NOT written" : ": NOT opened");
    return ok;
}

bool home_drawing_wait(void) { return home_picker_is_open() || live_busy() || talk_busy() || draw_busy() || camplay_busy(); }
static bool read_all(const char *p, uint8_t *b, size_t n, uint8_t *piece)   // through the piece: whole sectors, straight in
{
    int fd = open(p, O_RDONLY);
    size_t got = 0;
    ssize_t k;
    while (fd >= 0 && got < n && (k = read(fd, piece, n - got < PIECE ? n - got : PIECE)) > 0) { memcpy(b + got, piece, (size_t)k); got += (size_t)k; }
    if (fd >= 0) close(fd);
    return got == n;
}
bool home_drawing_moves(uint32_t id, char *name, size_t n) { hd_name(id, true, name, n); return made(name); }

static atomic_bool s_making;   // one at a time: two would write the same file
static hd_made_t make_moving(uint32_t id, char *name, size_t n, bool (*stop)(void));
hd_made_t home_drawing_make_moving(uint32_t id, char *name, size_t n, bool (*stop)(void))
{
    if (home_drawing_moves(id, name, n)) return HD_MADE;
    if (atomic_exchange(&s_making, true)) return HD_STOPPED;
    hd_made_t r = make_moving(id, name, n, stop);
    atomic_store(&s_making, false);
    return r;
}
static hd_made_t make_moving(uint32_t id, char *name, size_t n, bool (*stop)(void))
{
    char p[96];
    long long t;
    int frames = 0, gap = 0, side = 0, got = 0;
    bool stopped = false;
    snprintf(p, sizeof(p), GDIR "/a%08u/done", (unsigned)id);
    FILE *f = fopen(p, "r");
    if (!f) return HD_NOT;
    got = fscanf(f, "%lld %d %d %d", &t, &frames, &gap, &side);
    fclose(f);
    if (got < 2 || frames < 2 || frames > GIF_MAX_FRAMES) return HD_NOT;
    if (got < 3 || gap < 20 || gap > 2000) gap = 200;
    bool idx = got == 4 && side == CLIP8_SIDE, same = idx;
    int64_t t0 = esp_timer_get_time();
    uint16_t pal[2][256];   // (1 KB of the worker's 8)
    for (int i = 0; same && i < frames; i++) {   // one palette for them all: a byte a pixel, half the card's work
        snprintf(p, sizeof(p), GDIR "/a%08u/%02d.idx", (unsigned)id, i);
        int fd = open(p, O_RDONLY);
        same = fd >= 0 && read(fd, pal[i > 0], 512) == 512 && (i == 0 || !memcmp(pal[0], pal[1], 512));
        if (fd >= 0) close(fd);
    }
    size_t bytes = same ? CLIP8_BYTES : (size_t)HD_SIDE * HD_SIDE * 2;
    uint8_t *px = bigbuf_get_if_room(bytes, 256 * 1024);   // (it isn't urgent: only with plenty over)
    uint8_t *piece = heap_caps_aligned_alloc(64, PIECE, MALLOC_CAP_SPIRAM);
    clip8_out_t o = { .fd = -1 };
    bool ok = px && piece && open_out(&o, name) && hd_head(put, &o, frames, frames * gap, same ? pal[0] : NULL);
    for (int i = 0; ok && i < frames; i++) {
        if (stop && stop()) { stopped = true; ok = false; break; }
        if (same) {
            snprintf(p, sizeof(p), GDIR "/a%08u/%02d.idx", (unsigned)id, i);
            ok = read_all(p, px, CLIP8_BYTES, piece) && hd_frame(put, &o, px + CLIP8_PAL, true);
        } else {
            if (idx) {   // its bytes into the picture's end, then each looked up from the front: it never overtakes itself
                uint8_t *at = px + bytes - CLIP8_BYTES;
                uint16_t *to = (uint16_t *)px;
                snprintf(p, sizeof(p), GDIR "/a%08u/%02d.idx", (unsigned)id, i);
                ok = read_all(p, at, CLIP8_BYTES, piece);
                memcpy(pal[0], at, CLIP8_PAL);
                for (int k = 0; ok && k < HD_SIDE * HD_SIDE; k++) { uint8_t v = at[CLIP8_PAL + k]; to[k] = pal[0][v]; }
            } else {
                snprintf(p, sizeof(p), GDIR "/a%08u/%02d.jpg", (unsigned)id, i);
                struct stat st;
                uint8_t *jpg = stat(p, &st) == 0 && st.st_size > 0 && st.st_size < 400 * 1024 ? psram_malloc_if_room((size_t)st.st_size, PSRAM_ROOM_SPARE) : NULL;
                int fd = jpg ? open(p, O_RDONLY) : -1;
                ok = fd >= 0 && read(fd, jpg, (size_t)st.st_size) == st.st_size;
                if (fd >= 0) close(fd);
                ok = ok && camplay_decode_scaled(jpg, (int)st.st_size, (uint16_t *)px, HD_SIDE);
                heap_caps_free(jpg);
            }
            ok = ok && hd_frame(put, &o, px, false);
        }
        vTaskDelay(1);
    }
    ok = close_out(&o, name, ok);
    heap_caps_free(piece);
    bigbuf_put(px);
    use_log("home drawing: %u's %d moving frames %s in %d ms (%s)", (unsigned)id, frames, ok ? "made" : stopped ? "let go for now" : px ? "NOT made" : "not made: no room",
            (int)((esp_timer_get_time() - t0) / 1000), same ? "one palette" : idx ? "a palette each" : "from JPEGs");
    return ok ? HD_MADE : stopped ? HD_STOPPED : HD_NOT;
}

// ---- every moving drawing's file, made once, while nobody is at it
#define ALONE_MS (60 * 1000)
static atomic_bool s_due = true, s_fill_on;   // (true: once a start, for those from before 29 Dec)
void home_drawing_due(void) { atomic_store(&s_due, true); }
static bool alone(void)
{
    bsp_display_lock(-1);
    bool a = lv_display_get_inactive_time(NULL) > ALONE_MS;
    bsp_display_unlock();
    return a && !home_drawing_wait() && !sync_face_upload();
}
static bool touched(void) { return !alone(); }
static void fill_task(void *arg)
{
    (void)arg;
    home_picker_keep(touched);
    uint32_t *g = heap_caps_malloc(GALLERY_MAX * sizeof(*g), MALLOC_CAP_SPIRAM);
    int n = g ? gallery_ids(g, GALLERY_MAX) : 0, move = 0, have = 0, now = 0, not = 0;
    bool stop = touched();
    if (stop) atomic_store(&s_due, true);
    for (int i = 0; i < n && !stop; i++) {
        char nm[48];
        bool anim = false;
        if (!gallery_name(g[i], nm, sizeof(nm), &anim) || !anim) continue;
        move++;
        if (home_drawing_moves(g[i], nm, sizeof(nm))) { have++; continue; }
        hd_made_t r = home_drawing_make_moving(g[i], nm, sizeof(nm), touched);
        if (r == HD_MADE) now++;
        else if (r == HD_NOT) not++;
        else { stop = true; atomic_store(&s_due, true); }   // the rest when Puffs is left alone again
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    if (n > 0 && !stop) tidy(0);   // those whose drawing was deleted
    heap_caps_free(g);
    if (now || not || !stop) use_log("home drawing: %d of %d drawings move, %d ready before, %d made now, %d couldn't be%s", move, n, have, now, not, stop ? "; the rest later" : "");
    atomic_store(&s_fill_on, false);
    vTaskDeleteWithCaps(NULL);
}
void home_drawing_tick(void)
{
    static int64_t next = 90 * 1000000LL;   // not while it's starting
    if (!atomic_load(&s_due) || atomic_load(&s_fill_on) || esp_timer_get_time() < next) return;
    next = esp_timer_get_time() + 10 * 1000000LL;
    if (!storage_ready() || !alone()) return;
    atomic_store(&s_due, false);
    atomic_store(&s_fill_on, true);
    if (xTaskCreatePinnedToCoreWithCaps(fill_task, "homefill", 8192, NULL, 1, NULL, 1, MALLOC_CAP_SPIRAM) != pdPASS) { atomic_store(&s_fill_on, false); atomic_store(&s_due, true); }
}
