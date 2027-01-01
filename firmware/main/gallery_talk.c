// A talk about a drawing (gallery_talk.h): its bubble in Messages, its line in battery.log, and the silent practice.
#include "gallery_talk.h"
#include <dirent.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "bsp/esp-bsp.h"
#include "call_mem.h"
#include "cam_alert.h"
#include "camplay.h"
#include "draw.h"
#include "draw_logic.h"   // DRAW_RAM_MAX
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "gallery.h"
#include "gallery_logic.h"
#include "live.h"
#include "misc/cache/instance/lv_image_cache.h"
#include "nav.h"
#include "owner_guard.h"
#include "psram_top.h"
#include "storage.h"
#include "talk.h"
#include "use_log.h"
#include "voicechat.h"

#define MINE_DARK 0x111111   // nav.c CAMCARD_DARK: no picture yet

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// ---------------------------------------------------------------- the line
static gt_talk_t s_t;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static atomic_bool s_practice;
void gallery_talk_begin(uint32_t id, bool over, bool moving)
{
    (void)over;
    portENTER_CRITICAL(&s_mux);
    s_t = (gt_talk_t){ .id = id, .on = id != 0, .moving = moving, .practice = atomic_load(&s_practice), .t0 = now_ms(), .msgs_ms = -1 };
    portEXIT_CRITICAL(&s_mux);
}
void gallery_talk_count(gt_count_t what)
{
    portENTER_CRITICAL(&s_mux);
    gt_count(&s_t, what);
    portEXIT_CRITICAL(&s_mux);
}
void gallery_talk_messages(void)
{
    portENTER_CRITICAL(&s_mux);
    if (s_t.on && s_t.msgs_ms < 0) s_t.msgs_ms = (int)(now_ms() - s_t.t0);
    portEXIT_CRITICAL(&s_mux);
}

// ---------------------------------------------------------------- your drawing's bubble
#define MINES 8                         // rows remembered; one older stays dark
typedef struct {
    uint32_t id;
    lv_obj_t *b, *part[MEDIA_PARTS], *tail;   // tail: the dark bubble's, till the picture (with its own) is in
    media_pic_t pic;
    lv_image_dsc_t d[MEDIA_PARTS];
    bool sharp, tried;                  // from the picture itself, not its thumbnail; that was tried
    bool lent;                          // the draw task is decoding its picture over the one it has
    int64_t seen;                       // last in view
    uint8_t *small;                     // the picture small (MINE_SW square), kept when it goes: never black, back at once
    lv_obj_t *small_im;                 // ...at its own size in the dark bubble's middle, till it's enlarged (never as it's drawn)
    lv_image_dsc_t small_d;
} mine_t;
static EXT_RAM_BSS_ATTR mine_t s_mine[MINES];
static int s_mine_n;
static uint32_t s_ahead_id;             // made as the call began, for the bubble its first words bring
static media_pic_t s_ahead;
static bool s_ahead_sharp;
static uint8_t *s_ahead_small;
static atomic_uint s_loading;           // the draw task is reading that one

// Room for one: never a failed ask (each gives mem_rescue's last block away), and MINE_SPARE left over for the call
#define MINE_SPARE (64 * 1024)
static bool mine_alloc(media_pic_t *m, int r)
{
    if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < media_pic_largest(GALLERY_MINE_IW, GALLERY_MINE, r, -MEDIA_BUBBLE_TAIL) + PSRAM_ROOM_SPARE ||
        heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < media_pic_bytes(GALLERY_MINE_IW, GALLERY_MINE, r, -MEDIA_BUBBLE_TAIL) + MINE_SPARE) return false;
    return media_pic_alloc(m, GALLERY_MINE_IW, GALLERY_MINE, r, -MEDIA_BUBBLE_TAIL);
}
static bool mine_make(media_pic_t *m, const uint16_t *px, int side)
{
    int r = nav_chat_bubble_r();
    if (!px || !mine_alloc(m, r)) return false;
    media_pic_make(m, GALLERY_MINE_IW, GALLERY_MINE, r, -MEDIA_BUBBLE_TAIL, GALLERY_MINE_UP, px, side);
    return true;
}
#define MINE_SW 60
static uint8_t *mine_small(const media_pic_t *m)   // read back from its parts, its shape too: a few ms
{
    uint8_t *b = psram_malloc_if_room(MINE_SW * MINE_SW * 3, PSRAM_ROOM_SPARE);
    if (b) media_small_make(b, MINE_SW, MINE_SW, NULL, 0, m, GALLERY_MINE_IW, GALLERY_MINE, nav_chat_bubble_r(), -MEDIA_BUBBLE_TAIL, GALLERY_MINE_UP);
    return b;
}
static void mine_keep_small(mine_t *m, uint8_t **b)   // b taken (freed if it has one)
{
    if (m->small || !*b) { heap_caps_free(*b); *b = NULL; return; }
    m->small = *b;
    *b = NULL;
    m->small_d = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, .w = MINE_SW, .h = MINE_SW, .stride = MINE_SW * 2 },
                                   .data_size = MINE_SW * MINE_SW * 3, .data = m->small };
    lv_image_set_src(m->small_im, &m->small_d);
}
static void mine_drop(mine_t *m)
{
    if (!media_pic_ok(&m->pic)) return;
    for (int i = 0; i < MEDIA_PARTS; i++) {
        if (m->b) lv_image_set_src(m->part[i], NULL);
        lv_image_cache_drop(&m->d[i]);
    }
    if (m->lent) m->pic = (media_pic_t){ 0 };   // the draw task is writing it, and frees it
    else media_pic_free(&m->pic);
    m->sharp = m->tried = m->lent = false;
    if (!m->b) return;
    lv_obj_set_style_bg_opa(m->b, LV_OPA_COVER, 0);   // the dark bubble, as any picture's here without its pixels
    lv_obj_remove_flag(m->tail, LV_OBJ_FLAG_HIDDEN);
    if (m->small) lv_obj_remove_flag(m->small_im, LV_OBJ_FLAG_HIDDEN);
}
static void mine_forget(mine_t *m)      // its row went, or its slot is another's
{
    mine_drop(m);
    if (m->small) {
        if (m->b) lv_image_set_src(m->small_im, NULL);
        lv_image_cache_drop(&m->small_d);
        heap_caps_free(m->small);
    }
    *m = (mine_t){ 0 };
}
static void mine_trim(int keep)         // the longest out of view go first; 0: all, room is wanted
{
    for (;;) {
        int held = 0, old = -1;
        for (int i = 0; i < MINES; i++) if (media_pic_ok(&s_mine[i].pic)) {
            held++;
            if (keep && s_mine[i].b && nav_chat_open() && !nav_chat_off(s_mine[i].b)) continue;   // (on the glass it stays)
            if (old < 0 || s_mine[i].seen < s_mine[old].seen) old = i;
        }
        if (held <= keep || old < 0) return;
        mine_drop(&s_mine[old]);
    }
}
static void ahead_drop(void) { media_pic_free(&s_ahead); heap_caps_free(s_ahead_small); s_ahead_small = NULL; s_ahead_id = 0; }
static void mine_set(mine_t *m, media_pic_t *pic, bool sharp)   // pic taken
{
    mine_drop(m);
    m->pic = *pic;
    *pic = (media_pic_t){ 0 };
    m->sharp = sharp;
    m->seen = now_ms();
    for (int i = 0; i < MEDIA_PARTS; i++) {
        media_part_t q = media_part(i, GALLERY_MINE_IW, GALLERY_MINE, nav_chat_bubble_r(), -MEDIA_BUBBLE_TAIL);
        m->d[i] = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = q.alpha ? LV_COLOR_FORMAT_RGB565A8 : LV_COLOR_FORMAT_RGB565,
                                                .w = q.w, .h = q.h, .stride = q.w * 2 },
                                    .data_size = media_part_bytes(q), .data = m->pic.p[i] };
        lv_image_set_src(m->part[i], &m->d[i]);
    }
    lv_obj_set_style_bg_opa(m->b, LV_OPA_TRANSP, 0);   // the picture is the bubble now, its tail its own
    lv_obj_add_flag(m->tail, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(m->small_im, LV_OBJ_FLAG_HIDDEN);
    mine_trim(GALLERY_MINE_KEEP);
}
void gallery_talk_mine(uint32_t id, const uint16_t *px, int side)
{
    int64_t t = now_ms();
    ahead_drop();
    mine_trim(GALLERY_MINE_KEEP - 1);
    bool ok = mine_make(&s_ahead, px, side);
    if (ok) { s_ahead_id = id; s_ahead_sharp = side >= GALLERY_MINE; s_ahead_small = mine_small(&s_ahead); }
    use_log("gallery: your drawing's bubble %s%d ms, from %d px; PSRAM free %u largest %u KB", ok ? "made ahead in " : "not made ahead, ",
            (int)(now_ms() - t), px ? side : 0, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}
static void mine_gone_cb(lv_event_t *e)
{
    lv_obj_t *b = lv_event_get_current_target(e);
    for (int i = 0; i < MINES; i++) if (s_mine[i].b == b) { s_mine[i].b = NULL; mine_forget(&s_mine[i]); }
}
static void mine_tap_cb(lv_event_t *e)
{
    uint32_t id = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    gallery_seen(id, true);
    gallery_seen(id, false);
    draw_open_gallery(id);
}
// LVGL draws what sticks out of an overflow-visible object only as far as its extra draw size, 0 as made: the tail was cut
// at the bubble's side (31 Dec, seen on the Mac's LVGL)
static void tail_room_cb(lv_event_t *e) { lv_event_set_ext_draw_size(e, MEDIA_BUBBLE_TAIL); }
static void tail_room(lv_obj_t *o)
{
    lv_obj_add_event_cb(o, tail_room_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    lv_obj_refresh_ext_draw_size(o);
}
lv_obj_t *gallery_talk_bubble(lv_obj_t *row, uint32_t id, int r)
{
    tail_room(row);
    lv_obj_t *b = lv_obj_create(row);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, GALLERY_MINE, GALLERY_MINE);
    lv_obj_set_style_radius(b, r, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(MINE_DARK), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_OVERFLOW_VISIBLE);   // (the tail sticks out)
    tail_room(b);
    lv_obj_add_event_cb(b, mine_tap_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)id);
    mine_t *m = &s_mine[s_mine_n++ % MINES];
    mine_forget(m);                     // (a ninth: the oldest's slot)
    *m = (mine_t){ .id = id, .b = b, .tail = lv_image_create(b), .small_im = lv_image_create(b) };
    lv_obj_center(m->small_im);
    lv_obj_add_flag(m->small_im, LV_OBJ_FLAG_HIDDEN);
    const lv_image_dsc_t *t = nav_tail(MINE_DARK, r, false);
    if (t) lv_image_set_src(m->tail, t);
    lv_obj_align(m->tail, LV_ALIGN_BOTTOM_RIGHT, MEDIA_BUBBLE_TAIL, 0);
    for (int i = 0; i < MEDIA_PARTS; i++) {
        media_part_t q = media_part(i, GALLERY_MINE_IW, GALLERY_MINE, r, -MEDIA_BUBBLE_TAIL);
        m->part[i] = lv_image_create(b);
        lv_obj_set_pos(m->part[i], q.x, q.y);
        lv_obj_set_size(m->part[i], q.w, q.h);
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(b); i++) lv_obj_remove_flag(lv_obj_get_child(b, i), LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, mine_gone_cb, LV_EVENT_DELETE, NULL);
    if (s_ahead_id == id && media_pic_ok(&s_ahead)) { mine_keep_small(m, &s_ahead_small); mine_set(m, &s_ahead, s_ahead_sharp); s_ahead_id = 0; }   // there at once
    return b;
}
void gallery_talk_mine_room(void) { mine_trim(0); }
void gallery_talk_give(void)
{
    bsp_display_lock(-1);
    ahead_drop();
    mine_trim(0);
    bsp_display_unlock();
}

static uint8_t *off_card(const char *p, long most, long *n)   // a file of most bytes or fewer, whole
{
    int fd = open(p, O_RDONLY);
    if (fd < 0) return NULL;
    *n = lseek(fd, 0, SEEK_END);
    uint8_t *b = *n > 4 && *n <= most && lseek(fd, 0, SEEK_SET) == 0 ? psram_malloc_if_room(*n, MINE_SPARE) : NULL;
    bool ok = b && read(fd, b, *n) == *n;
    close(fd);
    if (!ok) { heap_caps_free(b); b = NULL; }
    return b;
}
static bool mine_give(uint32_t id, media_pic_t *pic, bool sharp)   // into its bubble, if that's still there and wants it
{
    bool in = false, bare = false;
    bsp_display_lock(-1);
    for (int i = 0; i < MINES; i++) bare |= s_mine[i].b && s_mine[i].id == id && !s_mine[i].small;
    bsp_display_unlock();
    uint8_t *small = bare ? mine_small(pic) : NULL;
    bsp_display_lock(-1);
    for (int i = 0; i < MINES && !in; i++)
        if (s_mine[i].b && s_mine[i].id == id && (sharp ? !s_mine[i].sharp : !media_pic_ok(&s_mine[i].pic))) { mine_keep_small(&s_mine[i], &small); mine_set(&s_mine[i], pic, sharp); in = true; }
    bsp_display_unlock();
    heap_caps_free(small);
    media_pic_free(pic);
    return in;
}
static uint32_t s_bad;                  // off the card meanwhile: asked for once, its bubble stays dark
static int64_t s_again;                 // no room just now: not before then
static bool thumb_in(uint32_t id)
{
    char p[64];
    long n = 0;
    gallery_thumb_path(id, p, sizeof(p));
    media_pic_t m = { 0 };
    uint8_t *thumb = off_card(p, GALLERY_THUMB_BYTES, &n);
    bool ok = n == GALLERY_THUMB_BYTES && mine_make(&m, (const uint16_t *)thumb, GALLERY_TILE);
    if (!thumb && access(p, F_OK) != 0) s_bad = id;
    heap_caps_free(thumb);
    if (!ok) { s_again = now_ms() + 2000; return false; }
    return mine_give(id, &m, false);
}
// Its small one enlarged, once, as a drawing's (nav.c camcard_soften); its picture is decoded over it
static bool mine_soften(uint32_t id)    // the main loop
{
    media_pic_t m = { 0 };
    uint8_t *small = psram_malloc_if_room(MINE_SW * MINE_SW * 3, PSRAM_ROOM_SPARE);
    bool ok = false;
    bsp_display_lock(-1);
    for (int i = 0; small && i < MINES && !ok; i++)
        if (s_mine[i].b && s_mine[i].id == id && s_mine[i].small && !media_pic_ok(&s_mine[i].pic)) { memcpy(small, s_mine[i].small, MINE_SW * MINE_SW * 3); ok = true; }
    bsp_display_unlock();
    ok = ok && mine_alloc(&m, nav_chat_bubble_r());
    if (ok) media_soft_make(&m, small, MINE_SW, MINE_SW, GALLERY_MINE_IW, GALLERY_MINE, nav_chat_bubble_r(), -MEDIA_BUBBLE_TAIL, GALLERY_MINE_UP);
    heap_caps_free(small);
    return ok && mine_give(id, &m, false);
}
// The one it has, to decode the picture itself over: never two in memory
static bool mine_lend(uint32_t id, media_pic_t *m)
{
    bool ok = false;
    bsp_display_lock(-1);
    for (int i = 0; i < MINES && !ok; i++)
        if (s_mine[i].b && s_mine[i].id == id && media_pic_ok(&s_mine[i].pic) && !s_mine[i].sharp && !s_mine[i].lent) { *m = s_mine[i].pic; s_mine[i].lent = ok = true; }
    bsp_display_unlock();
    return ok;
}
static bool mine_lent(uint32_t id, media_pic_t *m, bool sharp, bool tried)   // ...done. false: let go meanwhile, and freed now
{
    bool its = false;
    bsp_display_lock(-1);
    for (int i = 0; i < MINES && !its; i++) {
        mine_t *k = &s_mine[i];
        if (!k->lent || k->pic.p[0] != m->p[0]) continue;
        its = true;
        k->lent = false;
        k->sharp = sharp;
        k->tried = tried;
        *m = (media_pic_t){ 0 };
        for (int j = 0; j < MEDIA_PARTS; j++) { lv_image_cache_drop(&k->d[j]); lv_obj_invalidate(k->part[j]); }
    }
    bsp_display_unlock();
    media_pic_free(m);
    return its;
}
static void mine_row(void *ctx, int y, const uint16_t *row)
{
    media_pic_put_row(ctx, GALLERY_MINE_IW, GALLERY_MINE, nav_chat_bubble_r(), -MEDIA_BUBBLE_TAIL, y, row);
}
void gallery_talk_mine_load(uint32_t id)
{
    char p[64];
    long n = 0;
    int r = nav_chat_bubble_r();
    int64_t t = now_ms();
    media_pic_t m = { 0 };
    if (mine_lend(id, &m)) {
        bool there = gallery_file(id, false, p, sizeof(p));
        uint8_t *jpg = there ? off_card(p, DRAW_RAM_MAX, &n) : NULL;
        bool ok = jpg && camplay_decode_rows(jpg, (int)n, GALLERY_MINE_IW, GALLERY_MINE, mine_row, &m);
        bool later = there && !jpg && n > 4 && n <= DRAW_RAM_MAX;   // no room for its JPEG just now: not given up
        heap_caps_free(jpg);
        if (later) s_again = now_ms() + 2000;
        bool its = mine_lent(id, &m, ok, !later);
        use_log("gallery: your drawing's bubble %s in %d ms", ok && its ? "read again" : ok ? "read, let go meanwhile" : later ? "waits for room" : "keeps its small one", (int)(now_ms() - t));
        atomic_store(&s_loading, 0);
        return;
    }
    bool ok = gallery_file(id, false, p, sizeof(p)) && mine_alloc(&m, r);
    uint8_t *jpg = ok ? off_card(p, DRAW_RAM_MAX, &n) : NULL;
    ok = jpg && camplay_decode_rows(jpg, (int)n, GALLERY_MINE_IW, GALLERY_MINE, mine_row, &m);
    heap_caps_free(jpg);
    if (ok) {
        media_pic_round(&m, GALLERY_MINE_IW, GALLERY_MINE, r, -MEDIA_BUBBLE_TAIL, GALLERY_MINE_UP);
        ok = mine_give(id, &m, true);
        use_log("gallery: your drawing's bubble read again in %d ms", (int)(now_ms() - t));
    } else {
        media_pic_free(&m);
        bsp_display_lock(-1);
        bool has = false;
        for (int i = 0; i < MINES; i++) if (s_mine[i].b && s_mine[i].id == id) { s_mine[i].tried = true; has |= media_pic_ok(&s_mine[i].pic); }
        bsp_display_unlock();
        if (!has) thumb_in(id);
    }
    atomic_store(&s_loading, 0);
}
void gallery_talk_look(void)
{
    static int64_t last;
    if (now_ms() - last < 300) return;
    last = now_ms();
    uint32_t want = 0, better = 0, soft = 0, near = 0, near_better = 0;
    int near_off = 0;
    if (bsp_display_lock(20) != ESP_OK) return;
    const bool still = !nav_chat_moving();   // the SD card and its JPEG only while nothing moves
    if (nav_chat_open()) {
        const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), free_b = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        const int r = nav_chat_bubble_r();
        draw_pic_t c[MINES] = { 0 };
        for (int i = 0; i < MINES; i++) {
            mine_t *m = &s_mine[i];
            if (!m->b) continue;
            const int off = nav_chat_off(m->b);
            const bool seen = !off && lv_obj_is_visible(m->b), px = media_pic_ok(&m->pic);
            if (seen) m->seen = last;
            c[i] = (draw_pic_t){ .px = px, .seen = seen, .far = off > DRAW_PIC_FAR, .at = m->seen };
            if (seen) {
                if (!px && m->small) soft = m->id;
                else if (!px) want = m->id;
                else if (!m->sharp && !m->tried) better = m->id;
            } else if (off && off <= DRAW_PIC_NEAR) {
                if (!px && m->small && (!near || off < near_off)) { near = m->id; near_off = off; }
                else if (px && !m->sharp && !m->tried) near_better = m->id;
            }
        }
        // as the drawings' own (nav.c nav_chat_drawing_look): a screen away it goes, and with memory low the ones just out of view too
        unsigned drop = draw_pic_drop(c, MINES, GALLERY_MINE_KEEP, largest, DRAW_PIC_FLOOR);
        for (int i = 0; i < MINES; i++) if (drop >> i & 1u) {
            if (s_mine[i].id == near_better) near_better = 0;
            mine_drop(&s_mine[i]);
            c[i].px = false;
            use_log("gallery: your drawing's bubble let go off screen (%s; PSRAM largest %u KB)", c[i].far ? "a screen away" : largest < DRAW_PIC_FLOOR ? "memory" : "more than kept", (unsigned)(largest / 1024));
        }
        if (!soft && near && draw_pic_near(c, MINES, GALLERY_MINE_KEEP, near_off, free_b, largest, media_pic_bytes(GALLERY_MINE_IW, GALLERY_MINE, r, -MEDIA_BUBBLE_TAIL),
                                           media_pic_largest(GALLERY_MINE_IW, GALLERY_MINE, r, -MEDIA_BUBBLE_TAIL))) soft = near;
        if (!better) better = near_better;
    }
    bsp_display_unlock();
    if (soft) mine_soften(soft);
    if (!still) return;
    if (want == s_bad || last < s_again) want = 0;
    if (last < s_again) better = 0;
    uint32_t id = want ? want : better;
    if (!id || atomic_load(&s_loading)) return;
    atomic_store(&s_loading, id);
    if (draw_load_mine(id)) return;     // its picture, in the draw task
    atomic_store(&s_loading, 0);
    if (want) thumb_in(want);           // (that's making a drawing: its thumbnail now, its picture after)
}

void gallery_talk_end(const char *how, unsigned turns, unsigned int_kb, unsigned blk_kb, unsigned ps_kb)
{
    portENTER_CRITICAL(&s_mux);
    gt_talk_t t = s_t;
    s_t.on = false;
    portEXIT_CRITICAL(&s_mux);
    bsp_display_lock(-1);               // ended before any words: the bubble that never came
    ahead_drop();
    bsp_display_unlock();
    if (!t.on) return;
    char line[160];
    gt_line(line, sizeof(line), &t, how, turns, int_kb, blk_kb, ps_kb, voicechat_bar_fps());
    use_log_keep("%s", line);
}

// What there is, before the practice and after it (numbers only): drawings on the card, those the Gallery lists,
// and what Messages keeps
static void family_count(const char *when)
{
    int files = 0;
    DIR *d = opendir(STORAGE_ROOT "/puffs/gallery");
    for (struct dirent *e; d && (e = readdir(d));) files += gallery_id_of(e->d_name, ".jpg") > 0;
    if (d) closedir(d);
    uint32_t *ids = heap_caps_malloc(GALLERY_MAX * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
    int listed = ids ? gallery_ids(ids, GALLERY_MAX) : -1;
    heap_caps_free(ids);
    int lines = 0, bytes = 0;
    FILE *f = fopen(STORAGE_ROOT "/puffs/chat.txt", "r");
    for (int c; f && (c = fgetc(f)) != EOF; bytes++) lines += c == '\n';
    if (f) fclose(f);
    use_log_keep("gtalk %s: %d drawings on the card, %d listed; Messages keeps %d lines, %d bytes, shows %d", when, files, listed, lines, bytes, nav_chat_rows());
}
// ---------------------------------------------------------------- the practice: "gtalk <rounds>"
// Everything a talk about a drawing does but the talking: a call's memory held (live.c's callsim), the bar over the open
// drawing, made-up words that open Messages, five changes in a row (the picture once more, or the Mac's sample GIF: no
// request to OpenAI), an email's picture read whole and thrown away (no sign-in, nothing sent), closed. Muted: no mic and
// no sound. Its drawings are made up (the drawing test's sample), alone in the Gallery and Messages while it runs, so no
// screenshot of it shows a real one; after it both are as they were. The owner touching Puffs ends it at the next step
#define GT_CHANGES 5
#define GT_CALL_MS 240000
#define GT_SHOW_MS 90000
static int64_t s_from_ms;
static bool s_look;                     // "gtalk -1": one still drawing under a made-up request, left standing for a picture of it
static bool owner_here(void) { return owner_last_ms(NULL) > s_from_ms || atomic_load(&s_practice) == false; }
static bool step(int ms)                // waits; false: the owner is here
{
    for (; ms > 0 && !owner_here(); ms -= 100) vTaskDelay(pdMS_TO_TICKS(100));
    return !owner_here();
}
static bool one_change(void)
{
    if (!draw_test_change()) return false;
    for (int w = 0; w < 90000 && draw_busy(); w += 100) {
        if (!step(100)) return false;
        bool up = cam_alert_showing();
        if (up && !step(700)) return false;
        if (up) { bsp_display_lock(-1); cam_alert_close(); bsp_display_unlock(); }   // seen: back to Messages, as a tap
    }
    return step(500) && !draw_busy();
}
static void mail_read_only(void)
{
    char p[64];
    uint32_t id = gallery_call_drawing();
    gallery_talk_count(GT_MAIL);
    int fd = gallery_file(id, true, p, sizeof(p)) || gallery_file(id, false, p, sizeof(p)) ? open(p, O_RDONLY) : -1;
    char *b = fd >= 0 ? heap_caps_malloc(4096, MALLOC_CAP_SPIRAM) : NULL;
    long all = 0;
    for (ssize_t k; b && (k = read(fd, b, 4096)) > 0; all += k) vTaskDelay(1);
    if (fd >= 0) close(fd);
    heap_caps_free(b);
    gallery_talk_count(all > 0 ? GT_SENT : GT_MAILFAIL);   // (practice: read whole, sent nowhere)
}
static unsigned ps_block_kb(void) { return (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024); }
static bool one_round(bool moving, const char **why)
{
    bool ok = false;
    int made = 0;
    if (!nav_practice_rows(true)) { *why = "Messages is busy"; return false; }
    nav_show("gallery");
    if (step(1800)) {
        bsp_display_lock(-1);
        ok = gallery_test_open_kind(moving);
        bsp_display_unlock();
        if (!ok) *why = "no drawing to open";
    }
    if (ok && step(2500)) {
        if (!live_sim_start_for(GT_CALL_MS)) { *why = "busy"; ok = false; }
        else {
            step(300);
            nav_talk_practice(true);    // the bar over it; the first made-up words 1.2 s in open Messages
            ok = step(6500) && nav_chat_open();
            if (!ok) *why = "Messages didn't open";
            const int n = s_look ? 1 : GT_CHANGES;
            if (ok && s_look) nav_show("chatseed -1");
            while (ok && made < n && one_change()) made++;
            if (ok && made == n && s_look) { nav_show("chatfit"); step(9000); nav_show("chatseed 0"); }
            else if (ok && made == n) mail_read_only();
            else if (ok) *why = "a change didn't land";
            live_stop_by("the practice");
        }
    }
    bsp_display_lock(-1);
    if (cam_alert_showing()) cam_alert_close();   // stopped with one full screen
    bsp_display_unlock();
    nav_talk_practice(false);
    nav_practice_rows(false);           // its rows at once: whatever the owner does next is theirs
    for (int w = 0; w < 5000 && live_busy(); w += 100) vTaskDelay(pdMS_TO_TICKS(100));
    nav_show("home");
    if (owner_here()) *why = "the owner is here";
    return !**why;
}
static void practice_task(void *arg)
{
    int rounds = (int)(intptr_t)arg, went = 0;
    const char *why = "";
    use_log_keep("gtalk practice starts");   // (tools/harness/gallery_talk.py: its waits, bars and sent pictures from here)
    call_mem_watch(CALL_MEM_PRACTICE, true);   // from its first byte
    family_count("before");
    if (!draw_practice(true)) why = "no sample drawing (the Mac hands it over)";
    else if (!gallery_sample(true)) why = "its drawings aren't in the Gallery";
    else if (!rounds) step(GT_SHOW_MS);  // "gtalk 0": only the samples in the Gallery, for a look at it with none of the owner's
    s_look = rounds < 0;
    const int all = s_look ? 1 : 2 * rounds;
    for (int r = 0; r < all && !*why; r++) {
        if (!step(3000)) { why = "the owner is here"; break; }   // settled on home: the largest piece as it is at rest
        unsigned from = ps_block_kb();
        went += one_round(r & 1, &why);
        step(3000);
        use_log_keep("gtalk round %d %s: ps block %u to %u", r + 1, r & 1 ? "moving" : "still", from, ps_block_kb());
    }
    draw_practice(false);               // (its drawings and files, then the Gallery's two)
    gallery_sample(false);
    call_mem_watch(CALL_MEM_PRACTICE, false);
    family_count("after");
    use_log_keep("gtalk practice: %d of %d rounds whole%s%s", went, all, *why ? "; stopped: " : "", why);
    atomic_store(&s_practice, false);
    vTaskDeleteWithCaps(NULL);
}
bool gallery_talk_practice(int rounds)
{
    if (rounds < -1 || rounds > 5 || live_busy() || talk_busy() || draw_busy() || atomic_exchange(&s_practice, true)) return false;
    s_from_ms = owner_last_ms(NULL);
    if (xTaskCreateWithCaps(practice_task, "gtalk", 12288, (void *)(intptr_t)rounds, 3, NULL, MALLOC_CAP_SPIRAM) == pdPASS) return true;
    atomic_store(&s_practice, false);
    return false;
}
