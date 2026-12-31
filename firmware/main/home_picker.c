// See home_picker.h.
#include "ui_gone.h"
#include "home_picker.h"
#include "home_picker_logic.h"
#include "voicechat_face.h"
#include "voicechat.h"
#include "sprites.h"
#include "home_drawing.h"
#include "home_drawing_logic.h"
#include "gallery.h"
#include "gallery_logic.h"
#include "bigbuf.h"
#include "ui_status.h"
#include "nav.h"
#include "live.h"
#include "talk.h"
#include "face_show_logic.h"
#include "music.h"
#include "ui_drag.h"
#include "gesture_physics.h"
#include "bigbuf.h"
#include "ui_status.h"
#include "ui_drain.h"
#include "press_force.h"
#include "ui_micro.h"
#include "use_log.h"
#include "storage.h"
#include "psram_top.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "bsp/esp-bsp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "src/core/lv_obj_private.h"
#include "src/core/lv_obj_event_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_semibold_20);
static const char *TAG = "picker";

#define LIST_MAX 24        // as Faces' own list (nav.c PALS_MAX)
// springs (gesture_physics): response in s, damping. The zoom without a bounce, 90 % there in 100 ms (29 Dec: faster, and curved); the row with a hint of one
#define GROW_S   0.20f
#define ZOOM_D   1.0f
#define ROW_S    0.30f
#define ROW_D    0.84f
#define IN_PLACE_PX 6      // this near the middle a card is in place: its Click
#define CARD_BYTES ((size_t)HP_BOX * HP_BOX * 2)
#define AHEAD_SPARE (256 * 1024)   // PSRAM left over by what is only read ahead
#define ROW_OUT (HP_CX - HP_PITCH + HP_R + 1)   // the row this far on, the card on the side it leaves is off the glass
#define LIVE_MS 150        // after a card lands, before it moves
#define HOME_WAIT_MS 1500  // home's frame, or the chosen face's first one, no longer than this
#define NAME_Y 398
#define NAME_W 236         // the glass's width at the name's foot
#define MAKE_WAIT_MS 8000  // a drawing being made for home, no longer than this
#define EMPTY_TEXT "Ask Puffs to draw something"

typedef enum { ST_OFF, ST_SHRINK, ST_REST, ST_DRAG, ST_GLIDE, ST_WAIT, ST_GROW, ST_PULLED } state_t;
typedef enum { MID_CARD, MID_HOME, MID_LIVE } mid_t;   // what the middle card is drawn from: its still, home's frame, the player's

static lv_obj_t *s_stage, *s_name, *s_sw, *s_knob, *s_half[2], *s_empty;
static state_t s_st;
static mid_t s_mid;
static int s_k, s_dx, s_go;   // home's size (of 256), the row's slide (px), where a glide is heading
static bool s_cmd;            // a test's glide: no Click
static int s_way = 1;         // where the row last went: that side's card is read first (31 Dec: 12 of 15 openings go the same way as the one before)
static ui_drag_t s_g;
static lv_point_t s_p0;
static bool s_down, s_caught;     // a finger is on it; it caught the row moving
static float s_from;              // where the finger's way counts from (hp_magnet)
static int s_to, s_shift;         // the row's rest, from the card it left; and what's taken off once the next is the middle one
static int s_full_ms;             // ... and how long making it took
static uint16_t *s_full;          // home's whole picture, ready for the zoom (bigbuf, 434 KB; only while it moves or a hold nears)

// the list, and each face's place and grey once known (kept while Puffs is on; home_picker_forget)
static EXT_RAM_BSS_ATTR char s_face[LIST_MAX][24];
static EXT_RAM_BSS_ATTR vcf_look_t s_look[LIST_MAX];
// the drawings, newest first (gallery.c), and which side is up: each side remembers its place while the picker is open
enum { FACES, DRAWINGS };
static EXT_RAM_BSS_ATTR uint32_t s_gid[GALLERY_MAX];
static int s_side;
static struct { int n, i; bool read; } s_at[2];   // how many, the middle one, the list read since it opened
#define s_n s_at[s_side].n
#define s_i s_at[s_side].i
static vcf_look_t *s_draw_look;   // every drawing's (PSRAM)
static volatile int s_gen;    // looks made before the last one of these are stale
static EXT_RAM_BSS_ATTR int s_look_gen[LIST_MAX];
static vcf_look_t *s_home_look;   // home's own as it opened (PSRAM)

// three cards at most, each HP_BOX square
typedef struct { uint16_t *px; int face, clock; bool sad, none; } card_t;   // face -1: free; clock: vcface_clock_gen; sad: couldn't be read; none: no still kept yet, made once the row rests
static card_t s_card[3] = { { .face = -1 }, { .face = -1 }, { .face = -1 } };
// The two after the neighbours, their files as they are on the card (40-160 KB each), read while the row rests: a swipe's next card
// is unpacked from here as the row moves. Only while a picker rests or slides. p NULL: tried, couldn't
typedef struct { int face; uint8_t *p; } ahead_t;
static ahead_t s_ahead[2] = { { .face = -1 }, { .face = -1 } };
static volatile bool s_near;    // a finger rests on home: the neighbours' stills are read, nothing shows yet
static TaskHandle_t s_worker;   // (display lock)
static bool s_worker_end;       // the picker was freed: it goes, unless it opens again first
static volatile int s_epoch;           // each open its own: a card made for a closed picker is let go
static volatile uint32_t s_make, s_make_id;   // a drawing to make for home (the worker), the last asked for, and how that went
static volatile int s_made;           // 0: not yet, 1, -1
static EXT_RAM_BSS_ATTR char s_make_name[12], s_moved_name[12];
static volatile bool s_moved, s_moving_on;   // a moving one's frames are made; ... being made (home_move_task)

static lv_timer_t *s_live_t, *s_wait_t, *s_blank_t, *s_moved_t;
static bool s_wait_make;
static int64_t s_wait_at, s_opened_at, s_chosen_at;
static bool s_chosen;
static int s_live_face = -1;
static bool s_live_held;      // the middle card waits to move until the neighbours' stills are there
// a drawing that moves (29 Dec: in the switcher too, as the faces): the player plays its file for home in the
// middle card. What the worker knows of each; MV_MAKE: it moves, its file still to be made (home_drawing.c)
enum { MV_ASK, MV_STILL, MV_MAKE, MV_READY };
static EXT_RAM_BSS_ATTR uint8_t s_mv[GALLERY_MAX];
static int64_t s_land_at;     // when the middle card came to rest, for the log

// for the log: frames of the moves and of the live card, kept apart from what was read from the card
static int s_frames, s_live_n;
static int64_t s_move_at, s_frame_at, s_live_at, s_draw_us;
static int s_clicks, s_clicks_not;

static int64_t us(void) { return esp_timer_get_time(); }
static int ms_since(int64_t t) { return (int)((us() - t) / 1000); }
static bool open_now(void) { return s_st != ST_OFF; }
static bool awake(void) { return s_near || open_now(); }
static void click(bool did) { s_clicks++; if (!did) s_clicks_not++; }

// ------------------------------------------------------------------ cards
static card_t *card_of(int face)
{
    for (int i = 0; i < 3; i++) if (s_card[i].face == face && face >= 0) return &s_card[i];
    return NULL;
}
static bool near_there(void)   // both neighbours' stills are there, or can't be
{
    for (int by = -1; by <= 1; by += 2) {
        int i = hp_next(s_i, by, s_n);
        card_t *c = card_of(i);
        if (i != s_i && (!c || (!c->px && !c->sad))) return false;
    }
    return true;
}
// the card the three are round: the one the row glides to, once the one it leaves behind is off the glass
static int row_mid(void) { return s_go && LV_ABS(s_dx) > ROW_OUT ? hp_next(s_i, s_go, s_n) : s_i; }
static bool wanted(int face) { int m = row_mid(); return s_n > 0 && (face == m || face == hp_next(m, 1, s_n) || face == hp_next(m, -1, s_n)); }
static void card_free(card_t *c) { heap_caps_free(c->px); *c = (card_t){ .face = -1 }; }
static card_t *card_slot(int face)   // the face's own, a free one, or one no longer wanted
{
    card_t *c = card_of(face);
    for (int i = 0; !c && i < 3; i++) if (s_card[i].face < 0) c = &s_card[i];
    for (int i = 0; !c && i < 3; i++) if (!wanted(s_card[i].face)) c = &s_card[i];
    if (c && c->face != face) { card_free(c); c->face = face; c->clock = -1; }
    return c;
}
static bool look_ok(int i) { return s_side == DRAWINGS ? i >= 0 && i < s_n : i >= 0 && i < s_n && s_look_gen[i] == s_gen + 1 && !strcmp(s_look[i].face, s_face[i]); }
static const vcf_look_t *look_of(int i) { return s_side == DRAWINGS ? s_draw_look : &s_look[i]; }
static hp_face_t face_from(const vcf_look_t *l, const void *px)
{
    return (hp_face_t){ .px = px, .w = l->w, .h = l->h, .cx = l->cx, .y0 = l->y0, .scale = l->scale, .top = l->top, .dx = l->dx, .over = l->over };
}
static void bake(uint16_t *into, const hp_face_t *f, const hp_clock_t *c)
{
    memset(into, 0, (size_t)HP_BOX * HP_BOX * 2);
    hp_draw(into, HP_BOX, 0, 0, (hp_rect_t){ 0, 0, HP_BOX - 1, HP_BOX - 1 }, f, c, HP_BOX / 2, HP_BOX / 2, HP_K, 256, true);
}
// the frame the middle card is drawn from now, and its place; false: its still
static bool mid_scene(hp_face_t *f, hp_clock_t *c)
{
    const lv_image_dsc_t *d = NULL;
    const vcf_look_t *l = NULL;
    if (s_mid == MID_HOME) { d = vcface_frame(); l = s_home_look; }
    else if (s_mid == MID_LIVE && look_ok(s_i)) {
        const void *src = lv_image_get_src(s_stage);
        d = src && lv_image_src_get_type(src) == LV_IMAGE_SRC_VARIABLE ? src : NULL;
        l = look_of(s_i);
    }
    if (!l) return false;
    bool ok = d && d->data && d->header.w == l->w && d->header.h == l->h;
    if (!ok && s_mid == MID_LIVE) return false;
    *f = face_from(l, ok ? d->data : NULL);
    vcface_clock(c, l);
    return true;
}
static void live_said(void)   // one line for the time a card moved
{
    int ms = ms_since(s_live_at);
    if (s_live_n > 5 && ms > 700)
        use_log("picker: live %s %.1f fps (%d in %d ms), drawn in %.1f ms each", s_live_face < 0 ? "?" : s_side == DRAWINGS ? "drawing" : s_face[s_live_face],
                s_live_n * 1000.0 / ms, s_live_n, ms, s_draw_us / 1000.0 / s_live_n);
    s_live_n = 0;
    s_draw_us = 0;
    s_live_at = us();
}
// A card's own picture. The frame blocks waiting for a taker go first when nothing else holds it (29 Dec: refused
// with 848 KB of them waiting, and the neighbour stayed empty)
static uint16_t *room_px(size_t n)
{
    if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < n) bigbuf_trim_all();
    return heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < n ? NULL : heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
}
static uint16_t *card_px(void) { return room_px(CARD_BYTES); }

// the middle card's still made from the frame on it now: what slides is what was showing, no jump
static void hold_still(void)
{
    if (s_mid == MID_CARD) return;
    hp_face_t f;
    hp_clock_t c;
    int face = s_n > 0 ? s_i : -1;
    if (face < 0 || !mid_scene(&f, &c)) return;
    card_t *k = card_slot(face);
    if (!k) return;
    if (!k->px) k->px = card_px();
    if (!k->px) return;   // (drawn from the held frame meanwhile)
    bake(k->px, &f, &c);
    k->clock = vcface_clock_gen();
    if (s_mid == MID_LIVE) live_said();
    s_mid = MID_CARD;
}

static void worker_poke(void) { if (s_worker) xTaskNotifyGive(s_worker); }
static void changed(void) { lv_obj_invalidate(s_stage); }

static void live_arm(int ms);
static void name_show(int i);
static void ahead_free(void) { for (int i = 0; i < 2; i++) { heap_caps_free(s_ahead[i].p); s_ahead[i] = (ahead_t){ .face = -1 }; } }
static void cards_free(void) { ahead_free(); for (int i = 0; i < 3; i++) if (s_card[i].face >= 0) card_free(&s_card[i]); }
static void listed(void)   // the side that's up has its list: its middle card named, asked for, moving
{
    if (!open_now()) return;
    changed();
    if (s_st == ST_REST) { name_show(s_i); if (!s_down) live_arm(LIVE_MS); }
}
static int faces_read(char f[LIST_MAX][24])   // the faces on the card, in its order, as Faces lists them
{
    int n = 0;
    DIR *d = opendir("/sdcard/puffs/sprites");
    struct dirent *e;
    while (d && (e = readdir(d)) && n < LIST_MAX) {
        if (e->d_name[0] == '.' || strchr(e->d_name, '.') || strlen(e->d_name) >= sizeof(f[0]) || !sprites_pal_present(e->d_name)) continue;
        strlcpy(f[n++], e->d_name, sizeof(f[0]));
    }
    if (d) closedir(d);
    return n;
}
static void scan_faces(void)   // the worker
{
    static EXT_RAM_BSS_ATTR char f[LIST_MAX][24];
    int n = faces_read(f);
    bsp_display_lock(-1);
    bool up = s_side == FACES;
    s_at[FACES].read = true;
    if (n > 0 && (n != s_at[FACES].n || memcmp(f, s_face, sizeof(f[0]) * (size_t)n))) {
        char now[24] = "";
        if (s_at[FACES].n > 0) strlcpy(now, s_face[s_at[FACES].i], sizeof(now));
        else strlcpy(now, sprites_face(), sizeof(now));
        if (up) cards_free();   // (their numbers are another list's)
        memcpy(s_face, f, sizeof(f[0]) * (size_t)n);
        memset(s_look_gen, 0, sizeof(s_look_gen));
        s_at[FACES].n = n;
        s_at[FACES].i = 0;
        for (int i = 0; i < n; i++) if (!strcmp(s_face[i], now)) s_at[FACES].i = i;
        int at = s_at[FACES].i;
        if (up) s_live_face = s_live_face >= 0 ? at : -1;
        if (s_home_look && !strcmp(s_home_look->face, s_face[at])) { s_look[at] = *s_home_look; s_look_gen[at] = s_gen + 1; }
        if (up) listed();
    }
    bsp_display_unlock();
}
static void scan_drawings(void)
{
    static EXT_RAM_BSS_ATTR uint32_t g[GALLERY_MAX];
    int n = gallery_ids(g, GALLERY_MAX);
    bsp_display_lock(-1);
    bool up = s_side == DRAWINGS;
    if (!s_at[DRAWINGS].read || n != s_at[DRAWINGS].n || memcmp(g, s_gid, sizeof(g[0]) * (size_t)n)) {
        uint32_t now = s_at[DRAWINGS].n > 0 ? s_gid[s_at[DRAWINGS].i] : (uint32_t)hd_id(sprites_pal(), NULL);   // (none: -1, no such one)
        if (up) cards_free();
        memset(s_mv, MV_ASK, sizeof(s_mv));
        memcpy(s_gid, g, sizeof(g[0]) * (size_t)n);
        s_at[DRAWINGS].n = n;
        s_at[DRAWINGS].i = 0;
        for (int i = 0; i < n; i++) if (g[i] == now) s_at[DRAWINGS].i = i;
        s_at[DRAWINGS].read = true;
        if (up) listed();
    }
    bsp_display_unlock();
}

// ---- a card's still, made once and kept beside its face or drawing on the SD card (home_picker_logic.h hp_kept_t; 31 Dec)
typedef struct {
    int i, side, epoch, gen;
    uint32_t id;
    char face[24];
    bool have, ahead;        // l is known; it's only read ahead
    bool (*stop)(void);      // Puffs left alone (home_picker_keep); NULL: a picker's
    vcf_look_t l;
} job_t;
static bool job_over(void *ctx)
{
    const job_t *j = ctx;
    return j->stop ? j->stop() : j->epoch != s_epoch || s_st == ST_WAIT || s_st == ST_GROW || (j->ahead && s_st != ST_REST);
}
static void kept_path(const job_t *j, char *p, size_t n)
{
    if (j->side == DRAWINGS) gallery_card_path(j->id, p, n);
    else snprintf(p, n, "/sdcard/puffs/sprites/%s/card.bin", j->face);   // (a new set, a hidden face: its folder goes, and this with it)
}
static uint32_t frames_bytes(const job_t *j)
{
    char p[96];
    struct stat st;
    snprintf(p, sizeof(p), "/sdcard/puffs/sprites/%s/idle.bin", j->face);
    return j->side == FACES && stat(p, &st) == 0 ? (uint32_t)st.st_size : 0;
}
static bool face_look(job_t *j, int w, int h, const int box[4], uint32_t tint)
{
    char line[160];
    j->have = vcface_look(&j->l, j->face, w, h, box, voicechat_face_profile(j->face, line, sizeof(line)) ? line : NULL, tint);
    return j->have;
}
// Its file, open, with the look in *j; -1: none, or made for another frame, place or card
static int kept_open(job_t *j, hp_kept_t *h)
{
    char p[96];
    kept_path(j, p, sizeof(p));
    int fd = open(p, O_RDONLY);
    if (fd < 0) return -1;
    bool ok = read(fd, h, sizeof(*h)) == sizeof(*h) && !memcmp(h->magic, "PCRD", 4) && h->ver == HP_KEPT_VER &&
              h->bytes <= CARD_BYTES - sizeof(*h) && h->of == frames_bytes(j);
    if (ok && !j->have) {
        const int box[4] = { h->box[0], h->box[1], h->box[2], h->box[3] };
        ok = face_look(j, h->w, h->h, box, h->tint);
    }
    const vcf_look_t *l = &j->l;
    ok = ok && h->w == l->w && h->h == l->h && h->cx == l->cx && h->y0 == l->y0 && h->scale == l->scale && h->top == l->top && h->dx == l->dx;
    if (ok && lseek(fd, 0, SEEK_SET) == 0) return fd;
    close(fd);
    return -1;
}
typedef struct { sprites_rows_t *r; job_t *j; } rows_t;
static bool rows_next(void *ctx, uint16_t *into, int n)
{
    rows_t *k = ctx;
    return !job_over(k->j) && sprites_rows_next(k->r, into, n);
}
// Made from the face's frame or the drawing, into px (raw: hp_finish still to come) and *h. false: *room, or it couldn't be read
static bool kept_make(job_t *j, uint16_t *px, hp_kept_t *h, bool *room)
{
    *h = (hp_kept_t){ .magic = { 'P', 'C', 'R', 'D' }, .ver = HP_KEPT_VER, .of = frames_bytes(j) };
    memset(px, 0, CARD_BYTES);
    bool ok = false;
    *room = true;
    if (j->side == DRAWINGS) {
        uint8_t *still = (uint8_t *)gallery_picture(j->id);   // the only full-size picture held
        if (!still && !j->ahead) {   // no room (29 Dec, an empty card): the blocks waiting for a taker go, once more
            bigbuf_trim_all();
            still = (uint8_t *)gallery_picture(j->id);
        }
        hp_face_t f = face_from(&j->l, still);
        if (still) hp_draw(px, HP_BOX, 0, 0, (hp_rect_t){ 0, 0, HP_BOX - 1, HP_BOX - 1 }, &f, NULL, HP_BOX / 2, HP_BOX / 2, HP_K, 0, true);
        for (int i = 0; i < HP_BOX; i++) h->cut[i] = HP_NO_CUT;
        ok = still != NULL;
        bigbuf_put(still);
    } else {
        int w = 0, t = 0, box[4];
        rows_t k = { .j = j };
        ok = sprites_measure_look(j->face, &w, &t, box, &h->tint) && face_look(j, w, t, box, h->tint) && j->l.scale > 0 && !job_over(j) &&
             (k.r = sprites_rows_open(j->face, &w, &t)) && w == j->l.w && t == j->l.h;
        if (ok) {
            hp_face_t f = face_from(&j->l, NULL);
            int rows = hp_bake_need(&f);
            uint16_t *buf = room_px((size_t)rows * w * 2);
            *room = buf != NULL;
            ok = buf && hp_bake_rows(px, h->cut, &f, buf, rows, rows_next, &k);
            heap_caps_free(buf);
            for (int i = 0; i < 4; i++) h->box[i] = (int16_t)box[i];
        }
        sprites_rows_close(k.r);
    }
    const vcf_look_t *l = &j->l;
    h->w = (uint16_t)l->w; h->h = (uint16_t)l->h; h->cx = (int16_t)l->cx; h->y0 = (int16_t)l->y0;
    h->scale = (int16_t)l->scale; h->top = (int16_t)l->top; h->dx = (int16_t)l->dx;
    h->bytes = ok ? (uint32_t)hp_pack(px, NULL) : 0;
    return ok;
}
static uint8_t *kept_pack(const uint16_t *px, const hp_kept_t *h)   // the file's bytes; NULL: no room (kept another time)
{
    uint8_t *p = psram_malloc_if_room(sizeof(*h) + h->bytes, PSRAM_ROOM_SPARE);
    if (p) { memcpy(p, h, sizeof(*h)); hp_pack(px, p + sizeof(*h)); }
    return p;
}
static bool kept_save(job_t *j, const uint8_t *file)
{
    char p[96], tmp[104];
    size_t n = sizeof(hp_kept_t) + ((const hp_kept_t *)file)->bytes, at = 0;
    kept_path(j, p, sizeof(p));
    snprintf(tmp, sizeof(tmp), "%s.part", p);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0664);
    if (fd < 0) return false;
    while (at < n && !job_over(j)) {
        size_t k = LV_MIN(n - at, 8192u);
        if (write(fd, file + at, k) != (ssize_t)k) break;
        at += k;
    }
    bool ok = close(fd) == 0 && at == n;
    if (ok) { unlink(p); ok = rename(tmp, p) == 0; }
    if (!ok) unlink(tmp);
    return ok;
}
static int card_finish(uint16_t *px, const hp_kept_t *h, const vcf_look_t *l)   // which minute's clock it has
{
    hp_clock_t c;
    bsp_display_lock(-1);
    vcface_clock(&c, l);
    int gen = vcface_clock_gen();
    bsp_display_unlock();
    hp_finish(px, h->cut, l->over, &c);
    return gen;
}
static bool is_ahead(int i) { return s_n > 0 && !wanted(i) && (i == hp_next(s_i, 2, s_n) || i == hp_next(s_i, -2, s_n)); }
// what to read next (the lock is held); -1: nothing. *old: a block an unwanted card left, *file: its bytes, read ahead already
static int job_take(job_t *j, uint16_t **old, uint8_t **file, bool *kept_only)
{
    int i = -1;
    const bool still = s_st == ST_REST && !s_down;
    *kept_only = !still;   // (a finger rests on home, or the row moves: a small read at most, never a whole face)
    if (!awake() || s_st == ST_SHRINK || s_st == ST_WAIT || s_st == ST_GROW || s_n < 1 || (j->ahead && !still)) return -1;
    if (j->ahead) {
        for (int by = 2 * s_way; i < 0; by = -by) {
            int c = hp_next(s_i, by, s_n);
            if (is_ahead(c) && s_ahead[0].face != c && s_ahead[1].face != c) i = c;
            if (by == -2 * s_way) break;
        }
    } else
        for (int k = 0; k < 3 && i < 0; k++) {
            int c = hp_next(row_mid(), k == 0 ? 0 : k == 1 ? s_way : -s_way, s_n);
            if (c == s_i && (s_mid != MID_CARD || s_near)) continue;   // the middle one is home's, or moves: its still comes from that
            card_t *was = card_of(c);
            if (was && (was->sad || (was->none && *kept_only) || (was->px && was->clock == vcface_clock_gen()))) continue;
            i = c;
        }
    if (i < 0) return -1;
    j->i = i;
    j->side = s_side;
    j->epoch = s_epoch;
    j->gen = s_gen;
    if (s_side == DRAWINGS) { j->id = s_gid[i]; snprintf(j->face, sizeof(j->face), "drawing %u", (unsigned)j->id); }   // (never its name)
    else strlcpy(j->face, s_face[i], sizeof(j->face));
    j->have = look_ok(i);
    if (j->have) j->l = *look_of(i);
    if (j->ahead) return i;
    for (int k = 0; k < 2; k++) if (s_ahead[k].face == i) { *file = s_ahead[k].p; s_ahead[k] = (ahead_t){ .face = -1 }; }
    for (int k = 0; k < 3 && !*old; k++) if (s_card[k].face >= 0 && s_card[k].px && !wanted(s_card[k].face)) { *old = s_card[k].px; s_card[k].px = NULL; card_free(&s_card[k]); }
    return i;
}
// One card (or, ahead: one file) that's missing or has another minute's clock: its kept still read and unpacked; none kept: made, and
// kept. false: none missing
static bool make_one(bool ahead)
{
    job_t j = { .ahead = ahead };
    uint16_t *px = NULL;
    uint8_t *file = NULL;
    bool kept_only, room = true, made = false, ok = false, none = false;
    bsp_display_lock(-1);
    int i = job_take(&j, &px, &file, &kept_only);
    bsp_display_unlock();
    if (i < 0) return false;
    const bool was_ahead = file != NULL;
    int64_t t0 = us();
    hp_kept_t h;
    h.bytes = 0;
    int clock = -1, fd = -1;
    if (file) memcpy(&h, file, sizeof(h));
    else fd = kept_open(&j, &h);
    none = !file && fd < 0;
    const size_t n = none ? 0 : sizeof(h) + h.bytes, room_now = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (ahead) room = room_now >= AHEAD_SPARE + (none ? CARD_BYTES + CARD_BYTES / 2 : n);
    if (none ? !kept_only && room : !ahead) {
        if (!px) px = card_px();
        room = px != NULL;
    }
    if (file && px) ok = hp_unpack(px, file + sizeof(h), h.bytes);
    else if (fd >= 0 && room) {
        uint8_t *at = ahead ? file = psram_malloc_if_room(n, PSRAM_ROOM_SPARE) : (uint8_t *)px + CARD_BYTES - n;   // into the card's own end: no second block
        if (ahead && at && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < CARD_BYTES) { heap_caps_free(at); file = at = NULL; }   // the middle card's own still comes first (hold_still)
        room = at != NULL;
        ok = at && sprites_card_read(fd, at, n, job_over, &j) == n && (ahead || hp_unpack(px, at + sizeof(h), h.bytes));
    } else if (none && px) {
        made = ok = kept_make(&j, px, &h, &room);
        if (made) file = kept_pack(px, &h);
    }
    if (fd >= 0) close(fd);
    int read_ms = ms_since(t0);
    if (ok && px && !ahead) clock = card_finish(px, &h, &j.l);
    if (!ok || ahead) { heap_caps_free(px); px = NULL; }

    bsp_display_lock(-1);
    const bool over = job_over(&j);
    bool mine = j.epoch == s_epoch && awake() && j.side == s_side && i < s_n && (j.side == DRAWINGS ? s_gid[i] == j.id : !strcmp(s_face[i], j.face));
    if (mine && j.have && j.side == FACES && j.gen == s_gen) { s_look[i] = j.l; s_look_gen[i] = j.gen + 1; }
    card_t *c = mine && !over && !ahead && wanted(i) ? card_slot(i) : NULL;   // (tapped meanwhile: the neighbours are on their way out)
    if (c && px && !(i == s_i && s_mid != MID_CARD)) {
        heap_caps_free(c->px);
        *c = (card_t){ .px = px, .face = i, .clock = clock };
        px = NULL;
        if (open_now()) changed();
        if (i == s_i && s_st == ST_REST) live_arm(LIVE_MS);   // it landed before its picture: it moves now
    } else if (c && !px && c->px) c->clock = vcface_clock_gen();   // it keeps the last minute's (29 Dec: no room, and it was read again 9 times a second, 100 times)
    else if (c && !px && none && kept_only) c->none = true;
    else if (c && !px) c->sad = true;   // asked for again when the row next comes to rest
    bsp_display_unlock();
    heap_caps_free(px);
    if (none && kept_only) return true;
    use_log("picker: card %s%s in %d ms (%s %d)%s; PSRAM free %u largest %u KB", j.face, ahead ? " ahead" : "", ms_since(t0), was_ahead ? "unpacked" : none ? "made" : "read", read_ms,
            ok ? "" : over ? ": let go" : room ? ": couldn't be read" : ": no room", (unsigned)(room_now / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    if (made && file) {
        int64_t t = us();
        bool kept = kept_save(&j, file);
        use_log("picker: card %s %s, %u KB in %d ms", j.face, kept ? "kept" : "NOT kept", (unsigned)((sizeof(h) + h.bytes) / 1024), ms_since(t));
    }
    if (ahead && !over) {
        bsp_display_lock(-1);
        ahead_t *a = !job_over(&j) && is_ahead(i) ? is_ahead(s_ahead[0].face) ? &s_ahead[1] : &s_ahead[0] : NULL;
        if (a) { heap_caps_free(a->p); *a = (ahead_t){ .face = i, .p = ok ? file : NULL }; file = ok ? NULL : file; }
        bsp_display_unlock();
    }
    heap_caps_free(file);
    return true;
}
// Every face's still that isn't kept yet, while Puffs is left alone (home_drawing.c's task: after a start, a new face or profile).
// The drawings' are made as the row first comes by them
void home_picker_keep(bool (*stop)(void))
{
    char (*f)[24] = heap_caps_malloc(LIST_MAX * sizeof(*f), MALLOC_CAP_SPIRAM);
    int n = f ? faces_read(f) : 0, now = 0, not = 0;
    int64_t t0 = us();
    for (int i = 0; i < n && !stop(); i++) {
        job_t j = { .side = FACES, .stop = stop };
        hp_kept_t h;
        strlcpy(j.face, f[i], sizeof(j.face));
        int fd = kept_open(&j, &h);
        if (fd >= 0) { close(fd); continue; }
        bool room = false, ok = false;
        uint16_t *px = heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > CARD_BYTES + AHEAD_SPARE ? psram_malloc_if_room(CARD_BYTES, PSRAM_ROOM_SPARE) : NULL;
        uint8_t *file = px && kept_make(&j, px, &h, &room) ? kept_pack(px, &h) : NULL;
        heap_caps_free(px);
        ok = file && kept_save(&j, file);
        heap_caps_free(file);
        now += ok;
        not += !ok;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    heap_caps_free(f);
    if (now || not) use_log("picker: %d of %d faces' cards made and kept in %d ms, %d not", now, n, ms_since(t0), not);
}
// the middle drawing: does it move, is its file there? Not yet: made now, as long as it stays in the middle
static uint32_t s_move_id;
static bool move_stop(void)
{
    return !open_now() || s_side != DRAWINGS || s_st != ST_REST || s_down || s_n < 1 || s_gid[s_i] != s_move_id || live_busy() || talk_busy();
}
static void move_look(void)
{
    bsp_display_lock(-1);
    int i = s_i;
    bool go = open_now() && s_side == DRAWINGS && s_st == ST_REST && s_n > 0 && s_mv[i] != MV_STILL && s_mv[i] != MV_READY;
    uint32_t id = go ? s_gid[i] : 0;
    int was = go ? s_mv[i] : 0;
    bsp_display_unlock();
    if (!go) return;
    char nm[48];
    bool anim = false;
    int mv = MV_STILL;
    if (was == MV_MAKE || (gallery_name(id, nm, sizeof(nm), &anim) && anim)) {
        s_move_id = id;
        hd_made_t r = home_drawing_make_moving(id, nm, sizeof(nm), move_stop);
        mv = r == HD_MADE ? MV_READY : r == HD_STOPPED ? MV_MAKE : MV_STILL;
        if (r == HD_NOT) use_log("picker: drawing %u keeps its still: its moving frames couldn't be made", (unsigned)id);
    }
    bsp_display_lock(-1);
    if (i < s_at[DRAWINGS].n && s_gid[i] == id) {
        s_mv[i] = (uint8_t)mv;
        if (mv == MV_READY && open_now() && s_side == DRAWINGS && i == s_i && s_st == ST_REST && !s_down) live_arm(1);
    }
    bsp_display_unlock();
}
static void cards_make(void)   // every still that's missing; then the middle card may move (31 Dec: its clip took the card, and its own still the room, from a neighbour's)
{
    while (make_one(false)) vTaskDelay(1);
    bsp_display_lock(-1);
    if (s_live_held && near_there()) {
        s_live_held = false;
        if (s_st == ST_REST && !s_down) live_arm(1);
    }
    bsp_display_unlock();
    while (make_one(true)) vTaskDelay(1);   // the next swipe's
}
// its stack in PSRAM: it only touches the card and PSRAM (as Faces' own, nav.c)
static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        bsp_display_lock(-1);
        bool open = awake(), go = open && s_st != ST_SHRINK, look = !s_at[s_side].read;   // (shrunk() asks again: no card read while home shrinks)
        int side = s_side;
        const bool known = side == FACES && s_n > 0;
        uint32_t make = s_make;
        s_make = 0;
        const bool end = s_worker_end && !open && !make;
        if (end) { s_worker = NULL; s_worker_end = false; }
        bsp_display_unlock();
        if (end) vTaskDeleteWithCaps(NULL);
        if (make) {   // chosen: its file for home, once
            char nm[12];
            bool ok = home_drawing_make(make, NULL, nm, sizeof(nm));
            bsp_display_lock(-1);
            if (make == s_make_id) { strlcpy(s_make_name, nm, sizeof(s_make_name)); s_made = ok ? 1 : -1; }   // (else a later one is asked for)
            if (s_worker_end) worker_poke();   // (freed meanwhile: that poke was this round's, it goes on the next)
            bsp_display_unlock();
            continue;
        }
        if (go && look && known) cards_make();   // by the last opening's list, before it's read again
        if (go && look) { if (side == DRAWINGS) scan_drawings(); else scan_faces(); }
        if (go) cards_make();
        if (go) move_look();
    }
}

// ------------------------------------------------------------------ drawing
static void black(uint16_t *px, int stride, int bx, int by, const lv_area_t *c)
{
    for (int y = c->y1; y <= c->y2; y++) memset(px + (size_t)(y - by) * stride + (c->x1 - bx), 0, (size_t)(c->x2 - c->x1 + 1) * 2);
}
// The card's outline comes with the first few steps in, so a face on black is seen to shrink (30 Dec)
#define RING_K 15
static int ring_at(int k) { return k >= 256 ? 0 : LV_MIN(256, (256 - k) * 256 / RING_K); }
static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_event_stop_processing(e);   // never drawn as an image
    if (!layer || !layer->draw_buf || layer->color_format != LV_COLOR_FORMAT_RGB565) return;
    lv_area_t c;
    if (!lv_area_intersect(&c, &layer->_clip_area, &s_stage->coords) || !ui_layer_drain(layer, "picker")) return;
    if (!lv_area_intersect(&c, &c, &layer->buf_area)) return;
    int64_t t0 = us();
    uint16_t *px = (uint16_t *)layer->draw_buf->data;
    int stride = (int)layer->draw_buf->header.stride / 2, bx = layer->buf_area.x1, by = layer->buf_area.y1;
    int ox = s_stage->coords.x1, oy = s_stage->coords.y1;
    hp_rect_t clip = { c.x1, c.y1, c.x2, c.y2 };
    black(px, stride, bx, by, &c);
    int far = 256 - HP_K, gone = s_k - HP_K;   // 0: the card, far: home
    int cx = ox + HP_CX + s_dx, cy = oy + HP_CY - (HP_CY - 233) * gone / far;
    if (s_n > 1)
        for (int s = -1; s <= 1; s += 2) {
            int x = cx + s * hp_pitch(s_k);
            if (x + HP_R < c.x1 || x - HP_R > c.x2) continue;
            card_t *k = card_of(hp_next(s_i, s, s_n));
            if (k && k->px) hp_blit(px, stride, bx, by, clip, k->px, x, oy + HP_CY);
            else hp_draw_empty(px, stride, bx, by, clip, x, oy + HP_CY, HP_K);
        }
    hp_face_t f;
    hp_clock_t k;
    card_t *card = s_n > 0 ? card_of(s_i) : NULL;
    if (s_full && (s_st == ST_SHRINK || s_st == ST_GROW))
        hp_zoom(px, stride, bx, by, clip, s_full, cx, cy, s_k, ring_at(s_k));
    else if (s_mid != MID_CARD && mid_scene(&f, &k))
        hp_draw(px, stride, bx, by, clip, &f, &k, cx, cy, s_k, (far - gone) * 256 / far, s_k == HP_K && s_dx == 0);
    else if (card && card->px && s_k > HP_K) hp_zoom_card(px, stride, bx, by, clip, card->px, cx, cy, s_k, ring_at(s_k), s_st == ST_WAIT);
    else if (card && card->px) hp_blit(px, stride, bx, by, clip, card->px, cx, cy);
    else hp_draw_empty(px, stride, bx, by, clip, cx, cy, s_k);
    s_draw_us += us() - t0;
}
static void cover_cb(lv_event_t *e)
{
    lv_event_set_cover_res(e, LV_COVER_RES_COVER);   // black all over: nothing under it is drawn
    lv_event_stop_processing(e);
}
static int s_zoom1_ms;
static void ready_cb(lv_event_t *e)
{
    (void)e;
    if (!open_now()) return;
    s_frames++;
    s_frame_at = us();
    if (s_st == ST_GROW && s_zoom1_ms < 0 && s_k > HP_K) s_zoom1_ms = ms_since(s_chosen_at);
}

static void band(void)   // the row of cards
{
    lv_area_t a = { s_stage->coords.x1, s_stage->coords.y1 + HP_CY - HP_R - 1, s_stage->coords.x2, s_stage->coords.y1 + HP_CY + HP_R + 1 };
    lv_obj_invalidate_area(s_stage, &a);
}
// the player's next frame is on (the display lock is held, its task): the part of the card it changed
static void live_box(const face_box_t *b)
{
    if (s_mid != MID_LIVE) {
        if (s_st != ST_REST || s_live_face != s_i) return;
        s_mid = MID_LIVE;   // the first one: from the still to the moving card
        if (s_side == DRAWINGS) use_log("picker: a drawing moves %d ms after it came to rest", ms_since(s_land_at));
        s_live_at = us();
        s_live_n = 0;
        s_draw_us = 0;
        b = NULL;
    }
    s_live_n++;
    if (!b) { band(); return; }
    hp_face_t f = face_from(look_of(s_i), NULL);
    hp_rect_t r = hp_box(&f, b->x0, b->y0, b->x1, b->y1, s_stage->coords.x1 + HP_CX, s_stage->coords.y1 + HP_CY, HP_K);
    lv_area_t a = { r.x1, r.y1, r.x2, r.y2 };
    lv_obj_invalidate_area(s_stage, &a);
}

// ------------------------------------------------------------------ the live card
static void live_go(lv_timer_t *t)
{
    lv_timer_pause(t);
    if (s_st != ST_REST || s_down || s_n < 1 || !look_ok(s_i)) return;   // (no look yet: its card's arrival asks again)
    if (s_live_face == s_i && lv_image_get_src(s_stage)) { sprites_guest_freeze(false); return; }
    if (s_worker && !near_there()) { s_live_held = true; worker_poke(); return; }   // (cards_make asks again)
    char nm[24];
    if (s_side == FACES) strlcpy(nm, s_face[s_i], sizeof(nm));
    else if (s_mv[s_i] == MV_READY) hd_name(s_gid[s_i], true, nm, sizeof(nm));
    else { if (s_mv[s_i] != MV_STILL) worker_poke(); return; }   // (the worker looks, and asks again)
    if (s_mid == MID_HOME) hold_still();   // the player takes home's buffers now
    s_live_face = s_i;
    lv_image_set_src(s_stage, NULL);
    sprites_guest_drawn(nm, s_stage, live_box);
}
static void live_arm(int ms)
{
    lv_timer_set_period(s_live_t, (uint32_t)ms);
    lv_timer_reset(s_live_t);
    lv_timer_resume(s_live_t);
}
static void live_end(void)   // home's own frame comes back
{
    ahead_free();   // the row is left: no next swipe
    lv_timer_pause(s_live_t);
    s_live_held = false;
    if (s_mid == MID_LIVE) hold_still();
    if (s_mid == MID_LIVE) s_mid = MID_CARD;   // (no room for its still)
    if (s_live_face < 0) return;
    s_live_face = -1;
    sprites_guest_drawn(NULL, NULL, NULL);
    lv_image_set_src(s_stage, NULL);
}

// ------------------------------------------------------------------ moving
static void name_show(int i)
{
    char nm[48] = "";
    if (i < 0 || i >= s_n) {}
    else if (s_side == DRAWINGS) gallery_name(s_gid[i], nm, sizeof(nm), NULL);
    else face_title(s_face[i], nm, sizeof(nm));
    if (s_side == DRAWINGS && s_at[DRAWINGS].read && s_n < 1) lv_obj_remove_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    if (strcmp(lv_label_get_text(s_name), nm)) lv_label_set_text(s_name, nm);
}
static void switch_show(bool on)   // the switch, its white side the one that's up
{
    if (!on) { lv_obj_add_flag(s_sw, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_set_x(s_knob, s_side == DRAWINGS ? HP_SW_W / 2 : 4);
    for (int i = 0; i < 2; i++) lv_obj_set_style_text_color(s_half[i], lv_color_hex(i == s_side ? 0x111111 : 0xC0C0C1), 0);
    lv_obj_remove_flag(s_sw, LV_OBJ_FLAG_HIDDEN);
}
static void side_to(int side)   // the other side comes up where it was left
{
    if (side == s_side || s_st != ST_REST) return;
    live_end();
    cards_free();
    s_mid = MID_CARD;
    s_side = side;
    s_dx = 0;
    s_land_at = us();
    switch_show(true);
    name_show(s_i);
    changed();
    worker_poke();
    live_arm(LIVE_MS);
    use_log("picker: %s", side == DRAWINGS ? "Gallery" : "Faces");
}
static void half_cb(lv_event_t *e)
{
    bool quiet = ui_micro_tap_quiet();
    ui_micro_tap();
    click(!quiet);
    side_to((int)(intptr_t)lv_event_get_user_data(e));
}
static void neighbours_free(void);
static void move_begin(void) { s_frames = 0; s_draw_us = 0; s_move_at = s_frame_at = us(); }
static void move_said(const char *what)
{
    int ms = (int)((s_frame_at - s_move_at) / 1000);   // to its last frame: a spring's end may be too small to draw
    if (ms > 30 && s_frames) use_log("picker: %s %.1f fps (%d in %d ms), drawn in %.1f ms each", what, s_frames * 1000.0 / ms, s_frames, ms,
                                     s_draw_us / 1000.0 / s_frames);
}
static void size_exec(void *o, int32_t v)   // the rows the larger of the two covers: the rest is black already
{
    (void)o;
    if (v == s_k) return;
    int k = LV_MAX(v, s_k), r = 233 * k / 256 + 2, y = HP_CY - (HP_CY - 233) * (k - HP_K) / (256 - HP_K);
    s_k = v;
    if (s_st == ST_GROW && v >= HP_GONE_K) neighbours_free();   // off the glass
    lv_area_t a = { s_stage->coords.x1, s_stage->coords.y1 + LV_MAX(0, y - r - 2), s_stage->coords.x2, s_stage->coords.y1 + LV_MIN(465, y + r + 2) };
    lv_obj_invalidate_area(s_stage, &a);
}
static void slide_to(int v) { if (v != s_dx) { s_dx = v; band(); } }

// home's picture as it is now, whole, in one piece: the zoom copies it, smaller, instead of cutting the face out of the clock
// again in every strip of every frame. No room: the zoom draws home itself, as before
static void full_free(void) { bigbuf_put(s_full); s_full = NULL; }
static void full_make(void)
{
    const lv_image_dsc_t *d = vcface_frame();
    if (s_full || !d || !d->data || d->header.w != s_home_look->w || d->header.h != s_home_look->h) return;
    int64_t t0 = us();
    s_full = bigbuf_get_if_room(466 * 466 * 2, 64 * 1024);
    if (!s_full) return;
    hp_face_t f = face_from(s_home_look, d->data);
    hp_clock_t c;
    vcface_clock(&c, s_home_look);
    memset(s_full, 0, 466 * 466 * 2);
    hp_draw(s_full, 466, 0, 0, (hp_rect_t){ 0, 0, 465, 465 }, &f, &c, 233, 233, 256, 0, false);
    s_full_ms = ms_since(t0);
}
static void shrunk(void *o)
{
    (void)o;
    if (s_st != ST_SHRINK) return;
    move_said("open");
    s_st = ST_REST;
    full_free();
    for (int i = 0; i < 3; i++) s_card[i].sad = false;
    worker_poke();   // the neighbours' pictures, if there was no room for one while that was held
    changed();   // once more, smooth
    switch_show(true);
    nav_picker_landed();
}
static void in_place(void)   // the next card is the middle one, its last few px still to come
{
    s_i = hp_next(s_i, s_go, s_n);
    s_mid = MID_CARD;
    s_go = 0;
    if (!s_cmd) {
        bool quiet = ui_micro_tap_quiet();
        if (!quiet) ui_micro_ticks(1);   // one Click a card, as Faces
        click(!quiet);
    }
    for (int i = 0; i < 3; i++) if (s_card[i].face >= 0 && !wanted(s_card[i].face)) card_free(&s_card[i]);
    worker_poke();
    name_show(s_i);
}
static void slide_exec(void *o, int32_t v)
{
    (void)o;
    if (s_go && (LV_ABS(v - s_to) <= IN_PLACE_PX || (v < s_to) == (s_to < 0))) { in_place(); s_shift = s_to; }
    const int was = LV_ABS(s_dx);
    slide_to(v - s_shift);
    if (s_go && was <= ROW_OUT && LV_ABS(s_dx) > ROW_OUT) worker_poke();   // room for the card that comes next
}
static void landed(void *o)
{
    (void)o;
    if (s_st != ST_GLIDE) return;
    move_said("glide");
    s_st = ST_REST;
    s_go = 0;
    s_cmd = false;
    slide_to(0);
    name_show(s_i);
    s_land_at = us();
    live_arm(LIVE_MS);
    for (int i = 0; i < 3; i++) s_card[i].sad = false;   // what couldn't be read then may fit now
    worker_poke();   // and what the next swipe needs
}
static void glide(int go, float v)   // v: the finger's, px/ms
{
    s_go = s_n > 1 ? go : 0;
    if (s_go) s_way = s_go;
    s_to = -s_go * HP_PITCH;
    s_shift = 0;
    s_st = ST_GLIDE;
    worker_poke();
    move_begin();
    gp_spring(&s_dx, slide_exec, landed, (float)s_dx, (float)s_to, v, ROW_S, ROW_D);
}

// ------------------------------------------------------------------ choosing
// The tap: the card's still grows at once, home's own frame is made ready meanwhile and takes over as it lands (31 Dec: the zoom
// waited for that frame, 65 to 172 ms, or 1.1 s for a face of another size). It comes late: the still, large, stays
static int s_zoomed_ms, s_in_ms;   // from the tap, as s_zoom1_ms (its first frame): the zoom's end, home's frame (-1: not yet)
static bool s_tapped;
static void home_look_set(const char *name) { vcface_drawing_look(s_home_look, name); vcface_set_look_later(s_home_look); }
static void neighbours_free(void) { for (int i = 0; i < 3; i++) if (s_card[i].face >= 0 && s_card[i].face != s_i) card_free(&s_card[i]); }
static void wait_cb(lv_timer_t *t);
static void grown(void *o)
{
    (void)o;
    if (s_st != ST_GROW) return;
    move_said("grow");
    s_zoomed_ms = ms_since(s_chosen_at);
    s_st = ST_WAIT;
    vcface_clock_now();   // home's clock in this face's grey: nothing moves now
    wait_cb(s_wait_t);
    if (s_st != ST_WAIT) return;   // home
    lv_timer_resume(s_wait_t);
    changed();   // not there yet: once more, smooth
}
static void grow(void)
{
    s_st = ST_GROW;
    move_begin();
    gp_spring(&s_k, size_exec, grown, HP_K, 256, 0, GROW_S, ZOOM_D);
}
static void wait_cb(lv_timer_t *t)
{
    if (s_st != ST_WAIT && s_st != ST_GROW) { lv_timer_pause(t); return; }
    if (s_wait_make) {   // its file for home is being made
        if (!s_made && ms_since(s_wait_at) < MAKE_WAIT_MS) return;
        s_wait_make = false;
        s_chosen = s_made > 0 && sprites_set_pal_known(s_make_name, HD_SIDE, HD_SIDE);
        use_log("picker: %s in %d ms", s_chosen ? "chose a drawing" : "drawing NOT chosen, home stays", ms_since(s_wait_at));
        if (!s_chosen) { lv_timer_pause(t); nav_picker_home(false); return; }
        home_look_set(s_make_name);
        s_wait_at = us();
        return;
    }
    const lv_image_dsc_t *d = vcface_frame();
    bool ready = sprites_guest_over() && d && s_home_look && d->header.w == s_home_look->w && d->header.h == s_home_look->h;
    if (ready && s_in_ms < 0) s_in_ms = ms_since(s_chosen_at);
    if (s_st == ST_GROW || (!ready && ms_since(s_wait_at) < HOME_WAIT_MS)) return;
    lv_timer_pause(t);
    if (!ready) use_log("picker: home's frame didn't come after %d ms", ms_since(s_wait_at));
    if (!ready || s_k == 256) { vcface_clock_now(); nav_picker_home(s_chosen); return; }
    s_mid = MID_HOME;   // there was no still to grow: home's own picture does, now that it's there
    full_make();
    grow();
}
static void tap_begin(void)
{
    s_chosen_at = us();
    s_tapped = true;
    s_chosen = s_wait_make = false;
    s_zoom1_ms = s_zoomed_ms = s_in_ms = -1;
    hold_still();   // (made as the finger landed: nothing to do)
    live_end();
}
static void tap_go(void)
{
    lv_label_set_text(s_name, "");
    switch_show(false);
    s_wait_at = us();
    lv_timer_resume(s_wait_t);
    const card_t *c = card_of(s_i);
    if (c && c->px) { grow(); return; }
    neighbours_free();   // room for home's picture
    s_st = ST_WAIT;
}
static void choose_drawing(void)
{
    uint32_t id = s_gid[s_i];
    bool same = hd_id(sprites_pal(), NULL) == (long)id;
    tap_begin();
    if (!same) {
        s_wait_make = true;
        s_made = 0;
        s_make = s_make_id = id;
        worker_poke();
    }
    tap_go();
    use_log("picker: %s; clicks %d asked, %d skipped", same ? "kept the drawing" : "a drawing tapped", s_clicks, s_clicks_not);
}
static void choose(void)
{
    if (s_n < 1 || !s_home_look) return;
    if (s_side == DRAWINGS) { choose_drawing(); return; }
    const char *face = s_face[s_i];
    bool same = !strcmp(face, sprites_pal());
    if (!same && !look_ok(s_i)) return;   // not read yet: the card is still empty
    tap_begin();
    if (!same) {
        const vcf_look_t *l = &s_look[s_i];
        if (!sprites_size_fits(l->w, l->h)) music_drop_pictures();
        s_chosen = sprites_set_pal_known(face, l->w, l->h);
        if (s_chosen) { *s_home_look = *l; vcface_set_look_later(s_home_look); }
    }
    use_log("picker: %s (%s); clicks %d asked, %d skipped", same ? "kept the face" : s_chosen ? "chose a face" : "NOT chosen, the old face stays",
            face, s_clicks, s_clicks_not);
    if (!same && !s_chosen) { nav_picker_home(false); return; }
    tap_go();
}

// ------------------------------------------------------------------ touch
static void touch_cb(lv_event_t *e)
{
    lv_indev_t *in = lv_indev_active();
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t p = s_p0;
    if (in) lv_indev_get_point(in, &p);
    if (code == LV_EVENT_PRESSED) {
        s_caught = s_st == ST_GLIDE;
        if (s_caught) {   // the row still moving: it stops under the finger, where it is
            gp_spring_stop(&s_dx);
            move_said("glide");
            s_go = 0;
            s_cmd = false;
            s_st = ST_DRAG;
            move_begin();
        }
        s_from = hp_magnet_back(s_n < 2 ? s_dx * 4 : s_dx);
        s_down = s_st == ST_REST || s_st == ST_DRAG;
        if (!s_down) return;
        lv_timer_pause(s_live_t);
        sprites_guest_freeze(true);   // held on the frame it shows
        if (s_st == ST_REST) hold_still();   // its still now, not at the lift or the drag's first step (31 Dec: ~15 ms)
        ui_drag_begin(&s_g, p.x);
        s_p0 = p;
        return;
    }
    if (!s_down) return;
    if (code == LV_EVENT_PRESSING) {
        int dx = ui_drag_move(&s_g, p.x);
        if (s_st == ST_REST) {
            if (LV_ABS(dx) < HP_MOVE_PX || LV_ABS(p.y - s_p0.y) > LV_ABS(dx)) return;   // a tap still, or a pull down (nav.c)
            hold_still();
            s_st = ST_DRAG;
            move_begin();
        }
        int at = (int)lrintf(hp_magnet(s_from + dx));
        if (s_n < 2) at /= 4;   // the only one: it gives a little
        slide_to(LV_CLAMP(-HP_PITCH, at, HP_PITCH));
        name_show(hp_next(s_i, s_dx < -HP_PITCH / 2 ? 1 : s_dx > HP_PITCH / 2 ? -1 : 0, s_n));
        return;
    }
    s_down = false;
    if (s_st == ST_DRAG) {
        move_said("drag");
        ui_drag_move(&s_g, p.x);
        float v = ui_drag_velocity(&s_g);
        bool still = s_caught && LV_ABS(p.x - s_p0.x) < HP_MOVE_PX && LV_ABS(p.y - s_p0.y) < HP_MOVE_PX && LV_ABS(s_dx) < 24;
        if (!still || code != LV_EVENT_RELEASED) { glide(code == LV_EVENT_RELEASED ? hp_rest((float)s_dx, v) : 0, v); return; }
        slide_to(0);        // a tap as its last few px came in: on the card
        s_st = ST_REST;
    }
    if (s_st != ST_REST) return;   // pulled down meanwhile
    bool tap = code == LV_EVENT_RELEASED && LV_ABS(p.y - s_p0.y) < HP_MOVE_PX && LV_ABS(p.x - s_p0.x) < HP_MOVE_PX;
    int at = tap ? hp_let_go(0, 0, s_p0.x, s_p0.y) : 0;
    if (at) {
        bool quiet = ui_micro_tap_quiet();
        ui_micro_tap();   // (a whole-screen panel: the tap hook skips it)
        click(!quiet);
    }
    if (at == HP_PICK) { choose(); if (s_st != ST_REST) return; }
    else if (at) { s_cmd = true; hold_still(); glide(at, 0); return; }   // a peeking one slides in; the tap clicked already
    live_arm(LIVE_MS);
}

// ------------------------------------------------------------------ a moving drawing's frames, behind it
// one at a time, low: home shows it still meanwhile
static void home_move_task(void *arg)
{
    uint32_t id = (uint32_t)(uintptr_t)arg;
    char nm[12];
    hd_made_t r;
    do {
        while (home_drawing_wait()) vTaskDelay(pdMS_TO_TICKS(500));
        r = home_drawing_make_moving(id, nm, sizeof(nm), home_drawing_wait);
        if (r == HD_STOPPED) vTaskDelay(pdMS_TO_TICKS(500));   // (or being made already: there next time)
    } while (r == HD_STOPPED && hd_id(sprites_pal(), NULL) == (long)id);
    bool ok = r == HD_MADE;
    bsp_display_lock(-1);
    if (ok) strlcpy(s_moved_name, nm, sizeof(s_moved_name));
    s_moved = ok;
    s_moving_on = false;
    bsp_display_unlock();
    vTaskDeleteWithCaps(NULL);
}
static void moved_cb(lv_timer_t *t)   // made: home takes it once it's home that shows, the same picture going on moving
{
    if (s_moving_on) return;
    bool mine = s_moved && hd_id(sprites_pal(), NULL) == hd_id(s_moved_name, NULL) && strcmp(sprites_pal(), s_moved_name);
    if (!mine) { s_moved = false; lv_timer_pause(t); return; }
    if (open_now() || !nav_home_settled() || live_busy() || talk_busy() || !s_home_look) return;
    s_moved = false;
    lv_timer_pause(t);
    if (sprites_set_pal(s_moved_name)) { home_look_set(s_moved_name); vcface_clock_now(); }
}
static void move_start(void)   // home is a drawing that moves, and shows its still
{
    bool moving = false, anim = false;
    char nm[48];
    long id = hd_id(sprites_pal(), &moving);
    if (id < 0 || moving || s_moving_on || !gallery_name((uint32_t)id, nm, sizeof(nm), &anim) || !anim) return;
    s_moving_on = true;
    s_moved = false;
    if (xTaskCreatePinnedToCoreWithCaps(home_move_task, "homemove", 8192, (void *)(uintptr_t)id, 1, NULL, 1, MALLOC_CAP_SPIRAM) != pdPASS) { s_moving_on = false; return; }
    lv_timer_resume(s_moved_t);
}

// ------------------------------------------------------------------ in and out
void home_picker_build(lv_obj_t *panel)
{
    s_stage = lv_image_create(panel);   // an image to the player (it swaps its source), drawn here
    lv_obj_set_size(s_stage, 466, 466);
    lv_obj_set_pos(s_stage, 0, 0);
    lv_obj_add_flag(s_stage, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_stage, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s_stage, draw_cb, (lv_event_code_t)(LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS), NULL);
    lv_obj_add_event_cb(s_stage, cover_cb, (lv_event_code_t)(LV_EVENT_COVER_CHECK | LV_EVENT_PREPROCESS), NULL);
    lv_obj_add_event_cb(s_stage, touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_stage, touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_stage, touch_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_stage, touch_cb, LV_EVENT_PRESS_LOST, NULL);
    s_name = lv_label_create(panel);
    lv_obj_set_style_text_font(s_name, &inter_semibold_26, 0);
    lv_obj_set_style_text_color(s_name, lv_color_hex(0xF2F2F2), 0);
    lv_label_set_text(s_name, "");
    lv_obj_remove_flag(s_name, LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_long_mode(s_name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(s_name, NAME_W, lv_font_get_line_height(&inter_semibold_26));
    lv_obj_set_style_text_align(s_name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_name, LV_ALIGN_TOP_MID, 0, NAME_Y);
    s_empty = lv_label_create(panel);
    lv_obj_set_style_text_font(s_empty, &inter_semibold_26, 0);
    lv_obj_set_style_text_color(s_empty, lv_color_hex(0xF2F2F2), 0);
    lv_obj_set_style_text_align(s_empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(s_empty, 210);
    lv_label_set_text(s_empty, EMPTY_TEXT);
    lv_obj_align(s_empty, LV_ALIGN_CENTER, 0, HP_CY - 233);
    lv_obj_remove_flag(s_empty, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    s_sw = lv_obj_create(panel);   // Faces | Gallery, where the pill stood (it hides meanwhile)
    lv_obj_remove_style_all(s_sw);
    lv_obj_set_size(s_sw, HP_SW_W, HP_SW_H);
    lv_obj_set_pos(s_sw, HP_SW_X, HP_SW_Y);
    lv_obj_set_style_radius(s_sw, HP_SW_H / 2, 0);
    lv_obj_set_style_bg_color(s_sw, lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_bg_opa(s_sw, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_sw, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_sw, LV_OBJ_FLAG_HIDDEN);
    s_knob = lv_obj_create(s_sw);
    lv_obj_remove_style_all(s_knob);
    lv_obj_set_size(s_knob, HP_SW_W / 2 - 4, HP_SW_H - 8);
    lv_obj_set_pos(s_knob, 4, 4);
    lv_obj_set_style_radius(s_knob, HP_SW_H / 2 - 4, 0);
    lv_obj_set_style_bg_color(s_knob, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_knob, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_knob, LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = lv_obj_create(s_sw);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, HP_SW_W / 2, HP_SW_H);
        lv_obj_set_pos(b, i * HP_SW_W / 2, 0);
        lv_obj_set_ext_click_area(b, 8);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, half_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_half[i] = lv_label_create(b);
        lv_obj_set_style_text_font(s_half[i], &inter_semibold_20, 0);
        lv_label_set_text(s_half[i], i ? "Gallery" : "Faces");
        lv_obj_center(s_half[i]);
    }
    s_live_t = lv_timer_create(live_go, LIVE_MS, NULL);
    s_wait_t = lv_timer_create(wait_cb, 15, NULL);
    lv_timer_pause(s_live_t);
    lv_timer_pause(s_wait_t);
    if (!s_moved_t) {   // made again: what is home's stays (its look, a moving drawing's hand-over), never a second one
        s_moved_t = lv_timer_create(moved_cb, 500, NULL);
        lv_timer_pause(s_moved_t);
        lv_display_add_event_cb(lv_display_get_default(), ready_cb, LV_EVENT_RENDER_READY, NULL);
    }
    if (s_home_look) return;
    s_home_look = heap_caps_calloc(2, sizeof(*s_home_look), MALLOC_CAP_SPIRAM);
    if (s_home_look) { s_draw_look = s_home_look + 1; vcface_drawing_look(s_draw_look, "drawing"); }
}

// Home gives under the finger: its ready picture (full_make), smaller, over the face and under the rest. Nothing is made for it, and
// without the picture nothing moves. Only the ring's box, the last one's and this one's, is drawn and sent: the glass takes 27 ms for all of it
static lv_obj_t *s_press;
static int s_press_k = 256, s_press_n, s_press_in, s_press_in_ms;   // in: the frames of its way in
static int64_t s_press_us, s_press_at, s_press_last, s_press_gaps;
static int s_press_gap_n;                 // the time from one frame to the next while it moves
static lv_area_t s_press_box;             // what this step changes
static void press_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_event_stop_processing(e);
    if (!s_full || !layer || !layer->draw_buf || layer->color_format != LV_COLOR_FORMAT_RGB565) return;
    lv_area_t c;
    if (!lv_area_intersect(&c, &layer->_clip_area, &s_press->coords) || !ui_layer_drain(layer, "press")) return;
    if (!lv_area_intersect(&c, &c, &layer->buf_area)) return;
    int64_t t0 = us();
    uint16_t *px = (uint16_t *)layer->draw_buf->data;
    int stride = (int)layer->draw_buf->header.stride / 2, bx = layer->buf_area.x1, by = layer->buf_area.y1, far = 256 - HP_K, gone = s_press_k - HP_K;
    black(px, stride, bx, by, &c);
    const lv_area_t *o = &lv_obj_get_parent(s_press)->coords;
    hp_zoom(px, stride, bx, by, (hp_rect_t){ c.x1, c.y1, c.x2, c.y2 }, s_full, o->x1 + HP_CX, o->y1 + HP_CY - (HP_CY - 233) * gone / far, s_press_k, ring_at(s_press_k));
    s_press_us += us() - t0;
    if (c.y2 < s_press_box.y2) return;
    s_press_n++;
    if (s_press_n > 1 && us() - s_press_last < 60000) { s_press_gaps += us() - s_press_last; s_press_gap_n++; }
    s_press_last = us();
    if (ms_since(s_press_at) <= PRESS_EASE_MS) { s_press_in = s_press_n; s_press_in_ms = ms_since(s_press_at); }
}
static void press_off(void)
{
    if (s_press_n > 1) {
        const int ms = ms_since(s_press_at);
        use_log("press: home gave to %d of 256, in: %d frames in %d ms, all: %d in %d ms, drawn in %.1f ms each, a frame every %.1f ms", s_press_k, s_press_in, s_press_in_ms, s_press_n, ms, s_press_us / 1000.0 / s_press_n, s_press_gap_n ? s_press_gaps / 1000.0 / s_press_gap_n : 0.0); // (a slow finger's steps, over 60 ms apart, aren't counted)
    }
    s_press_n = s_press_gap_n = 0;
    s_press_gaps = 0;
    s_press_k = 256;
    if (s_press) lv_obj_add_flag(s_press, LV_OBJ_FLAG_HIDDEN);
}
void home_picker_press(float size)
{
    const int k = (int)(256 * size + 0.5f);
    if (open_now() || !s_full || k == s_press_k) return;
    if (!s_press) {
        lv_obj_t *face = vcface_obj();
        if (!face) return;
        s_press = lv_obj_create(face);
        lv_obj_remove_style_all(s_press);
        lv_obj_remove_flag(s_press, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_press, press_draw, (lv_event_code_t)(LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS), NULL);
        lv_obj_add_event_cb(s_press, cover_cb, (lv_event_code_t)(LV_EVENT_COVER_CHECK | LV_EVENT_PREPROCESS), NULL);
    }
    if (!s_press_n) { s_press_at = us(); s_press_us = 0; }
    const bool begins = lv_obj_has_flag(s_press, LV_OBJ_FLAG_HIDDEN) || s_press_k == 256;
    const int r = 233 * LV_MAX(k, begins ? 256 : s_press_k) / 256 + 3;   // the ring's, the larger of the two; 3: the middle moves by one
    lv_obj_t *on = lv_obj_get_parent(s_press);
    s_press_box = (lv_area_t){ LV_MAX(0, 233 - r), LV_MAX(0, 233 - r), LV_MIN(465, 233 + r), LV_MIN(465, 233 + r) };
    lv_area_move(&s_press_box, on->coords.x1, on->coords.y1);
    if (begins) {   // it begins: all of the glass, for the ring round it
        lv_obj_set_pos(s_press, 0, 0);
        lv_obj_set_size(s_press, 466, 466);
    }
    s_press_k = k;
    lv_obj_remove_flag(s_press, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate_area(s_press, &s_press_box);
}
static void aim(bool fresh)   // the lists stand at what home shows, the worker is there. fresh: a new opening, not one the resting finger began
{
    s_worker_end = false;
    if (!s_worker) xTaskCreatePinnedToCoreWithCaps(worker, "homepick", 8192, NULL, 2, &s_worker, 1, MALLOC_CAP_SPIRAM);
    if (fresh) { s_epoch++; s_at[FACES].read = s_at[DRAWINGS].read = false; }
    long id = hd_id(sprites_pal(), NULL);
    const int was = s_side;
    s_side = id > 0 ? DRAWINGS : FACES;
    if (s_side != was) cards_free();
    int at = -1;
    for (int i = 0; i < s_at[FACES].n; i++) if (!strcmp(s_face[i], sprites_face())) at = i;
    if (at < 0) s_at[FACES].n = 0;   // the list is read again: until then the one card
    s_at[FACES].i = at < 0 ? 0 : at;
    if (at >= 0 && s_side == FACES) { s_look[at] = *s_home_look; s_look_gen[at] = s_gen + 1; }
    at = -1;
    for (int i = 0; id > 0 && i < s_at[DRAWINGS].n; i++) if (s_gid[i] == (uint32_t)id) at = i;
    if (at < 0) s_at[DRAWINGS].n = 0;   // (a face on home: the newest, once the list is read)
    s_at[DRAWINGS].i = at < 0 ? 0 : at;
    s_dx = s_go = 0;
}
void home_picker_ready(bool on)
{
    if (open_now() || !s_home_look) return;
    if (!on) {
        press_off();
        full_free();
        if (!s_near) return;
        s_near = false;
        s_epoch++;               // (a read under way ends with its piece)
        cards_free();
        if (s_worker_end) worker_poke();
    } else if (vcface_look_now(s_home_look) && !strcmp(s_home_look->face, sprites_pal())) {
        full_make();
        if (s_near) return;
        aim(true);               // the neighbours' stills now: home's face is held, and a push takes 0.5 s and more (31 Dec)
        s_near = true;
        worker_poke();
    }
}
bool home_picker_open(void)
{
    const lv_image_dsc_t *d = vcface_frame();
    if (!s_home_look || !d || !vcface_look_now(s_home_look) || d->header.w != s_home_look->w || d->header.h != s_home_look->h ||
        strcmp(s_home_look->face, sprites_pal()) || (s_blank_t && !lv_timer_get_paused(s_blank_t))) return false;
    aim(!s_near);
    s_near = false;
    s_wait_make = false;
    s_opened_at = us();
    s_clicks = s_clicks_not = 0;
    click(true);             // (the push's own buzz: press_force.c)
    ui_status_hold(UI_STATUS_HOLD_PICK, true);   // the switch stands where the pill does
    full_make();   // (made ready during the hold: nothing to do)
    s_mid = MID_HOME;
    s_k = s_press_k;                      // from where the finger pressed it to
    press_off();
    s_down = s_chosen = s_tapped = false;
    s_st = ST_SHRINK;
    lv_label_set_text(s_name, "");
    use_log("picker: opens on %s, its picture %s in %d ms, neighbours %s; PSRAM free %u largest %u KB, internal %u largest %u KB", sprites_pal(), s_full ? "ready" : "NOT made", s_full ? s_full_ms : 0, s_n > 0 && near_there() ? "there" : "NOT there yet",
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
    move_begin();
    press_force_spring(&s_k, size_exec, shrunk, s_k, HP_K);
    return true;
}
void home_picker_settled(void)
{
    if (s_st == ST_PULLED) s_st = ST_REST;   // sprang back
    if (s_st != ST_REST) return;
    if (s_n > 0 || s_side == DRAWINGS) name_show(s_i);
    else {
        char nm[24];
        face_title(sprites_pal(), nm, sizeof(nm));
        lv_label_set_text(s_name, nm);
    }
    s_land_at = us();
    worker_poke();   // the card is read once the shrink is over
    live_arm(LIVE_MS);
}
static void blank_cb(lv_timer_t *t)   // home shows no face for the moment its buffers still hold another's frame
{
    if (!sprites_guest_over() && ms_since(s_wait_at) < HOME_WAIT_MS) return;
    vcface_blank(false);
    lv_timer_pause(t);
}
static void blank(void)
{
    if (sprites_guest_over()) return;
    s_wait_at = us();
    vcface_blank(true);
    if (!s_blank_t) s_blank_t = lv_timer_create(blank_cb, 15, NULL);
    lv_timer_resume(s_blank_t);
}
void home_picker_pull(void)
{
    if (s_st == ST_GLIDE) { gp_spring_stop(&s_dx); landed(NULL); }
    if (s_st == ST_DRAG) { s_st = ST_REST; s_dx = 0; band(); }
    if (s_st == ST_WAIT || s_st == ST_GROW) { vcface_clock_now(); blank(); }   // tapped, and pulled: no other face's frame in home's new place
    if (s_st != ST_REST) return;
    s_down = false;
    live_end();
    s_st = ST_PULLED;
    blank();
}
void home_picker_closed(void)
{
    if (!open_now()) return;
    gp_spring_stop(&s_k);
    gp_spring_stop(&s_dx);
    full_free();
    ui_status_hold(UI_STATUS_HOLD_PICK, false);
    lv_timer_pause(s_wait_t);
    live_end();
    s_st = ST_OFF;
    s_epoch++;
    s_down = false;
    s_wait_make = false;
    cards_free();
    switch_show(false);
    lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    ui_status_hold(UI_STATUS_HOLD_PICK, false);
    vcface_clock_now();   // (closed as it grew: nothing left to wait for)
    sprites_save_pal();
    blank();
    move_start();
    use_log("picker: closed after %d ms%s; PSRAM free %u largest %u KB, internal %u largest %u KB", ms_since(s_opened_at),
            s_chosen ? s_side == DRAWINGS ? ", with a drawing" : ", with another face" : ", home as it was",
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
    if (s_tapped) use_log("picker: tap to home %d ms: zoom's first frame %d, full size %d, home's frame there %d", ms_since(s_chosen_at), s_zoom1_ms, s_zoomed_ms, s_in_ms);   // (-1: not by then)
    ESP_LOGI(TAG, "closed");
}
void home_picker_freed(void)
{
    if (s_live_t) lv_timer_delete(s_live_t);
    if (s_wait_t) lv_timer_delete(s_wait_t);
    GONE(s_live_t); GONE(s_wait_t); GONE(s_stage); GONE(s_name); GONE(s_sw); GONE(s_knob); GONE(s_half); GONE(s_empty);
    s_worker_end = s_worker != NULL;
    worker_poke();
}
void home_picker_tick(void)
{
    static int gen;
    if (!open_now() || gen == vcface_clock_gen()) return;
    gen = vcface_clock_gen();
    if (s_mid != MID_CARD) band();
    worker_poke();   // the ready cards made again
}
bool home_picker_is_open(void) { return open_now(); }
bool home_picker_moving(void) { return s_st == ST_SHRINK || s_st == ST_GLIDE || s_st == ST_GROW; }
void home_picker_forget(void) { s_gen++; home_drawing_due(); }
bool home_picker_cmd(const char *what)
{
    if (s_st != ST_REST) return false;
    if (!strcmp(what, "swipe 1") || !strcmp(what, "swipe -1")) {
        lv_timer_pause(s_live_t);
        sprites_guest_freeze(true);
        hold_still();
        s_cmd = true;
        glide(what[6] == '-' ? -1 : 1, 0);
        return true;
    }
    if (!strcmp(what, "faces") || !strcmp(what, "gallery")) { side_to(what[0] == 'g' ? DRAWINGS : FACES); return true; }
    if (!strcmp(what, "tap")) { choose(); return s_st != ST_REST; }
    return false;
}
