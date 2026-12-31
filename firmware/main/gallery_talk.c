// A talk about a drawing (gallery_talk.h): its bubble in Messages, its line in battery.log, and the silent practice.
#include "gallery_talk.h"
#include <dirent.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "bsp/esp-bsp.h"
#include "cam_alert.h"
#include "draw.h"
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

#define YOU_BLUE 0x0A84FF   // nav.c CHAT_C_YOU: your bubbles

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
#define MINES 4                         // rows remembered; one older keeps its blue square
typedef struct { uint32_t id; lv_obj_t *im; uint16_t *px; lv_image_dsc_t d; } mine_t;
static mine_t s_mine[MINES];
static int s_mine_n;
static uint32_t s_ahead_id;             // made as the call began, for the bubble its first words bring
static uint16_t *s_ahead;

static uint16_t *mine_px(const uint16_t *thumb)
{
    uint16_t *px = psram_malloc_if_room((size_t)GALLERY_MINE_PX * GALLERY_MINE_PX * 2, PSRAM_ROOM_SPARE);
    int r = nav_chat_bubble_r() - GALLERY_MINE_IN;
    if (px) gallery_mine_make(px, GALLERY_MINE_PX, r > 0 ? r : 0, lv_color_to_u16(lv_color_hex(YOU_BLUE)), thumb, GALLERY_TILE);
    return px;
}
void gallery_talk_mine(uint32_t id, const uint16_t *thumb)
{
    heap_caps_free(s_ahead);
    s_ahead = thumb ? mine_px(thumb) : NULL;
    s_ahead_id = s_ahead ? id : 0;
}
static void mine_drop(mine_t *m)
{
    if (!m->px) return;
    if (m->im) lv_image_set_src(m->im, NULL);
    lv_image_cache_drop(&m->d);
    heap_caps_free(m->px);
    m->px = NULL;
}
static void mine_set(mine_t *m, uint16_t *px)
{
    m->px = px;
    m->d = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = GALLERY_MINE_PX,
                                         .h = GALLERY_MINE_PX, .stride = GALLERY_MINE_PX * 2 },
                             .data_size = GALLERY_MINE_PX * GALLERY_MINE_PX * 2, .data = (const uint8_t *)px };
    lv_image_set_src(m->im, &m->d);
}
static void mine_gone_cb(lv_event_t *e)
{
    lv_obj_t *im = lv_event_get_current_target(e);
    for (int i = 0; i < MINES; i++) if (s_mine[i].im == im) { s_mine[i].im = NULL; mine_drop(&s_mine[i]); s_mine[i].id = 0; }
}
static void mine_tap_cb(lv_event_t *e)
{
    uint32_t id = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    gallery_seen(id, true);
    gallery_seen(id, false);
    draw_open_gallery(id);
}
lv_obj_t *gallery_talk_bubble(lv_obj_t *row, uint32_t id, int r)
{
    lv_obj_t *b = lv_obj_create(row);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, GALLERY_MINE, GALLERY_MINE);
    lv_obj_set_style_radius(b, r, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(YOU_BLUE), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(b, mine_tap_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)id);
    lv_obj_t *im = lv_image_create(b);
    lv_obj_set_size(im, GALLERY_MINE_PX, GALLERY_MINE_PX);
    lv_obj_center(im);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    mine_t *m = &s_mine[s_mine_n++ % MINES];
    mine_drop(m);                       // (a fifth: the oldest's slot)
    m->id = id;
    m->im = im;
    lv_obj_add_event_cb(im, mine_gone_cb, LV_EVENT_DELETE, NULL);
    if (s_ahead && s_ahead_id == id) { mine_set(m, s_ahead); s_ahead = NULL; s_ahead_id = 0; }   // there at once
    return b;
}
void gallery_talk_mine_room(void) { for (int i = 0; i < MINES; i++) mine_drop(&s_mine[i]); }

static uint16_t *thumb_off_card(uint32_t id)
{
    char p[64];
    gallery_thumb_path(id, p, sizeof(p));
    int fd = open(p, O_RDONLY);
    if (fd < 0) return NULL;
    uint8_t *b = psram_malloc_if_room(GALLERY_THUMB_BYTES, PSRAM_ROOM_SPARE);
    bool ok = b && read(fd, b, GALLERY_THUMB_BYTES) == GALLERY_THUMB_BYTES;
    close(fd);
    if (!ok) { heap_caps_free(b); b = NULL; }
    return (uint16_t *)b;
}
void gallery_talk_look(void)
{
    static int64_t last;
    if (now_ms() - last < 300) return;
    last = now_ms();
    uint32_t want = 0;
    if (bsp_display_lock(20) != ESP_OK) return;
    if (nav_chat_open())
        for (int i = 0; i < MINES && !want; i++) if (s_mine[i].im && !s_mine[i].px && lv_obj_is_visible(s_mine[i].im)) want = s_mine[i].id;
    bsp_display_unlock();
    static uint32_t bad;                // off the card meanwhile: asked for once, its square stays blue
    if (!want || want == bad) return;
    uint16_t *thumb = thumb_off_card(want), *px = thumb ? mine_px(thumb) : NULL;
    char p[64];
    gallery_thumb_path(want, p, sizeof(p));
    if (!thumb && access(p, F_OK) != 0) bad = want;   // (no room just now: asked again)
    heap_caps_free(thumb);
    if (!px) return;
    bsp_display_lock(-1);
    for (int i = 0; i < MINES && px; i++) if (s_mine[i].im && !s_mine[i].px && s_mine[i].id == want) { mine_set(&s_mine[i], px); px = NULL; }
    bsp_display_unlock();
    heap_caps_free(px);
}

void gallery_talk_end(const char *how, unsigned turns, unsigned int_kb, unsigned blk_kb, unsigned ps_kb)
{
    portENTER_CRITICAL(&s_mux);
    gt_talk_t t = s_t;
    s_t.on = false;
    portEXIT_CRITICAL(&s_mux);
    bsp_display_lock(-1);               // ended before any words: the bubble that never came
    heap_caps_free(s_ahead);
    s_ahead = NULL;
    s_ahead_id = 0;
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
            while (ok && made < GT_CHANGES && one_change()) made++;
            if (ok && made == GT_CHANGES) mail_read_only();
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
    family_count("before");
    if (!draw_practice(true)) why = "no sample drawing (the Mac hands it over)";
    else if (!gallery_sample(true)) why = "its drawings aren't in the Gallery";
    else if (!rounds) step(GT_SHOW_MS);  // "gtalk 0": only the samples in the Gallery, for a look at it with none of the owner's
    for (int r = 0; r < 2 * rounds && !*why; r++) {
        if (!step(3000)) { why = "the owner is here"; break; }   // settled on home: the largest piece as it is at rest
        unsigned from = ps_block_kb();
        went += one_round(r & 1, &why);
        step(3000);
        use_log_keep("gtalk round %d %s: ps block %u to %u", r + 1, r & 1 ? "moving" : "still", from, ps_block_kb());
    }
    draw_practice(false);               // (its drawings and files, then the Gallery's two)
    gallery_sample(false);
    family_count("after");
    use_log_keep("gtalk practice: %d of %d rounds whole%s%s", went, 2 * rounds, *why ? "; stopped: " : "", why);
    atomic_store(&s_practice, false);
    vTaskDeleteWithCaps(NULL);
}
bool gallery_talk_practice(int rounds)
{
    if (rounds < 0 || rounds > 5 || live_busy() || talk_busy() || draw_busy() || atomic_exchange(&s_practice, true)) return false;
    s_from_ms = owner_last_ms(NULL);
    if (xTaskCreateWithCaps(practice_task, "gtalk", 12288, (void *)(intptr_t)rounds, 3, NULL, MALLOC_CAP_SPIRAM) == pdPASS) return true;
    atomic_store(&s_practice, false);
    return false;
}
