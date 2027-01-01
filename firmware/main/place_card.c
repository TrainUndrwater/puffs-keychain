// The place card: see place_card.h; its rules and look in place_logic.h.
//
// Memory: the card is a few LVGL objects (LVGL's heap is PSRAM). Its map, when it has one, is the one decoded map: the
// strip's top r rows RGB565A8 (366 x r x 3, 25 KB at r 23) and the rest RGB565 (366 x (150 - r) x 2, 93 KB), taken only
// while a card with that map is on screen in Messages, or ahead of it while Now shows the event (place_map_ready), and given back when
// Messages hides (camcards_release) or Now closes without it. The JPEG
// (50-70 KB) is read into PSRAM its own size bound and freed straight after the decode. The full screen is the camera
// player's own buffer (464 px, or 352 px when PSRAM is short), as a drawing's. The task's stack is in PSRAM; nothing
// here is kept in internal RAM but a few words (the HTTP client's buffers come and go with the fetch, as every bridge
// ask's do).
#include "place_card.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bsp/esp-bsp.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "cam_alert.h"
#include "cam_alert_logic.h"
#include "camplay.h"
#include "draw_logic.h"
#include "event_logic.h"
#include "mapbox.h"
#include "mapbox_logo.h"
#include "maps_logic.h"
#include "nav.h"
#include "now.h"
#include "now_scroll.h"
#include "place_logic.h"
#include "png_rows.h"
#include "sync.h"
#include "use_log.h"
#include "watch.h"

LV_FONT_DECLARE(inter_semibold_24);
LV_FONT_DECLARE(inter_regular_21);
LV_FONT_DECLARE(inter_semibold_17);
LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_bold_26);
LV_FONT_DECLARE(inter_regular_19);
LV_FONT_DECLARE(inter_regular_15);

static const char *TAG = "place";
_Static_assert(PLACE_MAP_W == MEDIA_BUBBLE_W, "the place card is a media bubble's width");
#define CARD_W       PLACE_MAP_W
#define PAD_H        18          // a text bubble's (nav.c CHAT_PAD_H)
#define PAD_TOP      12
#define PAD_BOTTOM   14
#define BADGE        40          // the pin badge, its 3 px rim the bubble's white (the drawing's brush badge is 46 on black)
#define BADGE_RIM    3
#define BADGE_IN     12          // its gap to the card's right edge
#define C_CARD       0xFDFDFD    // a Puffs bubble (nav.c CHAT_C_PAL)
#define C_INK        0x000000
#define C_OPEN       0x248A3D    // "Open ..." in green, dark enough on white (5.0:1)
#define SUB_FONT     (&inter_regular_21)
#define SUB_LINE     (PLACE_ADDR_MAX + PLACE_SHORT_MAX + 8)
#define CARDS        12          // as many as Messages keeps answers
#define LOOK_MS      100
#define EV_R         28          // the calendar card's corners
#define RETRY_MS     15000       // a map that didn't come: not asked again for this long (a 404 never)
#define FETCH_MS     6000
#define REST_MS      2000        // a map made ahead waits this long at most for what moves
#define AHEAD_FREE   (912 * 1024)    // PSRAM free besides a map made ahead: the slide's two pictures (424 KB each) and 64 KB
#define AHEAD_PIECE  (876 * 1024)    // ... and its largest piece: one of them, then UI_SLIDE_ONE_KB for the other

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// ---- the cards on screen (display lock)
typedef struct {
    lv_obj_t *card, *top, *body, *hit;   // hit: where a tap opens the full map (the place card: itself; the calendar card: its strip)
    int r;                               // the corners its strip needs
    bool foot;                           // the strip is at the card's foot: its bottom corners
    char id[PLACE_ID_MAX + 1];
    char title[PLACE_NAME_MAX + PLACE_ADDR_MAX + 8];
    char addr[PLACE_ADDR_MAX];   // the directions QR's destination (only that)
    char ask[PLACE_NAME_MAX + PLACE_ADDR_MAX];   // a talk's place that came without the Mac's map: what Puffs asks Mapbox for
    lv_obj_t *col;                               // its words: they make room for the strip once its map is here
    lv_obj_t *sub;                               // its address line, while the drive may still come: as high as with it from the start (31 Dec)
    int sub_h;
} card_t;
static EXT_RAM_BSS_ATTR card_t s_cards[CARDS];
static int s_ncards;
static lv_timer_t *s_look;
// the one decoded map (display lock): its parts, which card id they are, the radius they were made for
static uint8_t *s_top, *s_body;
static char s_pic_id[PLACE_ID_MAX + 1];
static int s_pic_r;
static EXT_RAM_BSS_ATTR lv_image_dsc_t s_dsc_top, s_dsc_body;

// ---- the task's jobs (s_mux)
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static char s_job_map[PLACE_ID_MAX + 1], s_job_full[PLACE_ID_MAX + 1];
static int s_job_r;
static bool s_job_foot, s_job_ahead;
static EXT_RAM_BSS_ATTR char s_job_title[sizeof(((card_t *)0)->title)];
static EXT_RAM_BSS_ATTR char s_job_addr[PLACE_ADDR_MAX];
static char s_fail_id[PLACE_ID_MAX + 1];   // the last map that didn't come, and until when it isn't asked again
static int64_t s_fail_until;
static atomic_bool s_task_on;

static card_t *find_card(const lv_obj_t *card)
{
    for (int i = 0; i < CARDS; i++) if (s_cards[i].card && (s_cards[i].card == card || s_cards[i].hit == card)) return &s_cards[i];
    return NULL;
}

// display lock held: the strip's pictures off every card, then (free) the pixels given back
static void unbind_all(bool free_px)
{
    for (int i = 0; i < CARDS; i++) {
        if (s_cards[i].top) lv_image_set_src(s_cards[i].top, NULL);
        if (s_cards[i].body) lv_image_set_src(s_cards[i].body, NULL);
    }
    lv_image_cache_drop(&s_dsc_top);
    lv_image_cache_drop(&s_dsc_body);
    if (!free_px) return;
    heap_caps_free(s_top);
    heap_caps_free(s_body);
    s_top = s_body = NULL;
    s_pic_id[0] = 0;
}
static void bind_pic(void)   // display lock held: the decoded map onto the cards with its id
{
    if (!s_top || !s_body) return;
    int r = s_pic_r;
    s_dsc_top = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8,
                                              .w = CARD_W, .h = r, .stride = CARD_W * 2 },
                                  .data_size = place_top_bytes(r), .data = s_top };
    s_dsc_body = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                                               .w = CARD_W, .h = PLACE_MAP_H - r, .stride = CARD_W * 2 },
                                   .data_size = place_body_bytes(r), .data = s_body };
    for (int i = 0; i < CARDS; i++)
        if (s_cards[i].card && s_cards[i].top && !strcmp(s_cards[i].id, s_pic_id)) {
            lv_image_set_src(s_cards[i].top, &s_dsc_top);
            lv_image_set_src(s_cards[i].body, &s_dsc_body);
        }
}

void place_cards_release(void) { unbind_all(true); }

// ---- the task: a card's map, or the full screen
typedef struct { uint8_t *top, *body; int r; bool foot; } rows_t;
static void put_row(void *ctx, int y, const uint16_t *row)
{
    rows_t *c = ctx;
    (c->foot ? place_put_foot_row : place_put_row)(c->top, c->body, c->r, y, row);
}
// Mapbox's one square picture: its middle for a card's strip, or as much of it as the full screen has room for
static void strip_row(void *ctx, int y, const uint16_t *row) { put_row(ctx, y - (MAPS_PIC - PLACE_MAP_H) / 2, row + (MAPS_PIC - PLACE_MAP_W) / 2); }
typedef struct { uint16_t *px; int side; } square_t;
static void full_row(void *ctx, int y, const uint16_t *row)
{
    const square_t *q = ctx;
    const int off = (MAPS_PIC - q->side) / 2;
    if (y >= off && y < off + q->side) memcpy(q->px + (size_t)(y - off) * q->side, row + off, (size_t)q->side * 2);
}
static bool wanted(void) { return nav_chat_open() || watch_now_up(); }   // display lock held
static void rest(void)   // a map made ahead: nothing of it while a sheet or Now's page moves (a finger that only presses is no move)
{
    for (int64_t until = now_ms() + REST_MS; now_ms() < until; vTaskDelay(pdMS_TO_TICKS(20))) {
        bsp_display_lock(-1);
        const bool go = !wanted() || !(nav_sheets_moving() || now_scroll_moving());
        bsp_display_unlock();
        if (go) return;
    }
}
static void ahead_row(void *ctx, int y, const uint16_t *row)
{
    if (y % 64 == 0) rest();
    strip_row(ctx, y, row);
}
static bool ahead_room(rows_t *c)   // its pixels, if they leave the slide its pictures in one piece each; else none
{
    const size_t was = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    c->top = heap_caps_malloc(place_top_bytes(c->r), MALLOC_CAP_SPIRAM);
    c->body = heap_caps_malloc(place_body_bytes(c->r), MALLOC_CAP_SPIRAM);
    const size_t big = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), left = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (c->top && c->body && left >= AHEAD_FREE && (big >= was || big >= AHEAD_PIECE)) return true;
    heap_caps_free(c->top);
    heap_caps_free(c->body);
    use_log("place card: not ahead, PSRAM %u KB, largest %u KB", (unsigned)(left / 1024), (unsigned)(big / 1024));
    return false;
}
static void part_opa(void *o, int32_t v) { lv_obj_set_style_image_opa(o, (lv_opa_t)v, 0); }
static void fade_in(lv_obj_t *part)   // on the grey that kept its place: nothing moves
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, part);
    lv_anim_set_exec_cb(&a, part_opa);
    lv_anim_set_values(&a, 0, 255);
    lv_anim_set_duration(&a, 200);
    lv_anim_start(&a);
}
static void failed(const char *id, int status)
{
    portENTER_CRITICAL(&s_mux);
    strlcpy(s_fail_id, id, sizeof(s_fail_id));
    s_fail_until = status == 404 ? INT64_MAX : now_ms() + RETRY_MS;   // the bridge doesn't have it: never
    portEXIT_CRITICAL(&s_mux);
}
// its JPEG from the bridge, in PSRAM (free it with heap_caps_free); NULL: none (*status says why, 0: no answer)
static uint8_t *fetch(const char *id, const char *size, int *n, int *status)
{
    *n = 0;
    *status = 0;
    if (!sync_connected()) return NULL;   // the Mac's unreachable: no map (the card stays without it)
    char path[64];
    snprintf(path, sizeof(path), "/place/map?id=%s&s=%s", id, size);
    uint8_t *jpg = heap_caps_malloc(PLACE_JPG_MAX, MALLOC_CAP_SPIRAM);
    if (!jpg) return NULL;
    *n = watch_bridge_get(path, jpg, PLACE_JPG_MAX, FETCH_MS, status);
    if (*n <= 4 || jpg[0] != 0xFF || jpg[1] != 0xD8) { heap_caps_free(jpg); *n = 0; return NULL; }
    uint8_t *fit = heap_caps_realloc(jpg, *n, MALLOC_CAP_SPIRAM);   // its own size while it decodes
    return fit ? fit : jpg;
}
static void card_map(const char *id, int r, bool foot, bool ahead)
{
    rows_t c = { .r = r, .foot = foot };
    if (ahead) {
        rest();
        if (!ahead_room(&c)) return;
    }
    int64_t t0 = now_ms();
    int n = 0, status = 0;
    const bool own = id[0] == 'm';          // Mapbox's, from the card
    size_t own_n = 0;
    uint8_t *jpg = own ? mapbox_png(id, &own_n) : fetch(id, "card", &n, &status);
    if (own) { n = (int)own_n; status = 404; }
    if (!jpg) { heap_caps_free(c.top); heap_caps_free(c.body); failed(id, status); ESP_LOGW(TAG, "%s: no map (%d)", id, status); return; }
    int64_t t1 = now_ms();
    if (!c.top) {
        c.top = heap_caps_malloc(place_top_bytes(r), MALLOC_CAP_SPIRAM);
        c.body = heap_caps_malloc(place_body_bytes(r), MALLOC_CAP_SPIRAM);
    }
    if (!c.top || !c.body) {   // the map shown before goes first: one at a time
        heap_caps_free(c.top);
        heap_caps_free(c.body);
        bsp_display_lock(-1);
        unbind_all(true);
        bsp_display_unlock();
        c.top = heap_caps_malloc(place_top_bytes(r), MALLOC_CAP_SPIRAM);
        c.body = heap_caps_malloc(place_body_bytes(r), MALLOC_CAP_SPIRAM);
    }
    bool ok = c.top && c.body;
    if (ok) {
        if (foot) place_foot_alpha(c.top, r, PLACE_FOOT);
        else place_top_alpha(c.top, r);
        ok = own ? png_rows(jpg, own_n, MAPS_PIC, MAPS_PIC, ahead ? ahead_row : strip_row, &c) : camplay_decode_rows(jpg, n, PLACE_MAP_W, PLACE_MAP_H, put_row, &c);
    }
    heap_caps_free(jpg);   // decoded: the JPEG goes at once
    if (!ok) {
        heap_caps_free(c.top);
        heap_caps_free(c.body);
        failed(id, 0);
        use_log("place card: no map (%s, %d KB; PSRAM largest %u KB)", c.top && c.body ? "it didn't decode" : "no room",
                n / 1024, (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        return;
    }
    bsp_display_lock(-1);
    if (!wanted()) {   // Messages and Now closed meanwhile: nothing stays
        bsp_display_unlock();
        heap_caps_free(c.top);
        heap_caps_free(c.body);
        return;
    }
    unbind_all(true);
    s_top = c.top;
    s_body = c.body;
    s_pic_r = r;
    strlcpy(s_pic_id, id, sizeof(s_pic_id));
    bind_pic();
    for (int i = 0; i < CARDS && nav_chat_open(); i++)
        if (s_cards[i].card && s_cards[i].top && !strcmp(s_cards[i].id, id)) { fade_in(s_cards[i].top); fade_in(s_cards[i].body); }
    bsp_display_unlock();
    use_log("place card: %d ms, map %d KB (fetched in %d ms; %u KB PSRAM in 2 parts)%s", (int)(now_ms() - t0), n / 1024,
            (int)(t1 - t0), (unsigned)((place_top_bytes(r) + place_body_bytes(r)) / 1024), ahead ? ", ahead" : "");
}
// the player's picture: 464 px if it fits by the clip's own rule, else 352 (a drawing's ladder, draw.c full_px)
static uint16_t *full_px(int *side)
{
    size_t free_now = heap_caps_get_free_size(MALLOC_CAP_SPIRAM), largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    int s = camplay_fits(free_now, largest, CAM_ALERT_PX, 1) ? CAM_ALERT_PX : CAM_STILL_PX;
    uint16_t *px = heap_caps_aligned_alloc(16, (size_t)s * s * 2 + 16, MALLOC_CAP_SPIRAM);
    *side = px ? s : 0;
    return px;
}
static void full_map(const char *id, const char *title, const char *addr)
{
    int64_t t0 = now_ms();
    cam_alert_make_room(true);   // what the player lets go once it lands goes now (the pal's frames, the cards' pixels)
    int side = 0;
    uint16_t *px = full_px(&side);
    if (!px) {   // the card's map and the media bubbles' pixels too, then once more
        bsp_display_lock(-1);
        unbind_all(true);
        bsp_display_unlock();
        nav_chat_media_drop_all();
        px = full_px(&side);
    }
    int n = 0, status = 0;
    const bool own = id[0] == 'm';          // Mapbox's: the same picture, whole
    size_t own_n = 0;
    uint8_t *jpg = !px ? NULL : own ? mapbox_png(id, &own_n) : fetch(id, "full", &n, &status);
    if (own) n = (int)own_n;
    square_t q = { px, side };
    bool ok = jpg && (own ? png_rows(jpg, own_n, MAPS_PIC, MAPS_PIC, full_row, &q) : camplay_decode_scaled(jpg, n, px, side));
    heap_caps_free(jpg);
    if (!ok) {
        heap_caps_free(px);
        cam_alert_make_room(false);
        use_log("place map: not opened (%s)", !px ? "no room" : !n ? "no map" : "it didn't decode");
        return;
    }
    cam_alert_place_dest(addr);   // the directions button's destination: the address only (none: no button)
    cam_alert_place_credit(own);
    char shown[PLACE_ID_MAX + 1];
    strlcpy(shown, id, sizeof(shown));
    shown[0] = 'p';   // the player has a pill (the name, the way there, Mapbox's makers) only for a place's "p..."
    cam_alert_picture(shown, title, px, side);   // the player's now: a tap or a swipe down closes it
    use_log("place map: full screen in %d ms, %d KB, %d px", (int)(now_ms() - t0), n / 1024, side);
}
static void place_task(void *arg)
{
    (void)arg;
    static EXT_RAM_BSS_ATTR char title[sizeof(s_job_title)];
    static EXT_RAM_BSS_ATTR char addr[sizeof(s_job_addr)];
    for (;;) {
        char map[PLACE_ID_MAX + 1], full[PLACE_ID_MAX + 1];
        portENTER_CRITICAL(&s_mux);
        const int r = s_job_r;
        const bool foot = s_job_foot, ahead = s_job_ahead;
        memcpy(map, s_job_map, sizeof(map));
        memcpy(full, s_job_full, sizeof(full));
        if (*full) { memcpy(title, s_job_title, sizeof(title)); memcpy(addr, s_job_addr, sizeof(addr)); }
        s_job_map[0] = s_job_full[0] = 0;
        portEXIT_CRITICAL(&s_mux);
        if (*full) full_map(full, title, addr);
        else if (*map) card_map(map, r, foot, ahead);
        else break;
    }
    atomic_store(&s_task_on, false);
    vTaskDeleteWithCaps(NULL);
}
static void kick(void)   // any task: the task, if it isn't running
{
    bool off = false;
    if (!atomic_compare_exchange_strong(&s_task_on, &off, true)) return;
    if (xTaskCreatePinnedToCoreWithCaps(place_task, "place", 6144, NULL, DRAW_TASK_PRIO, NULL, DRAW_TASK_CORE, MALLOC_CAP_SPIRAM) != pdPASS) {
        atomic_store(&s_task_on, false);   // asked again at the next look
        use_log("place card: no task (PSRAM largest %u KB)", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    }
}

// ---- LVGL (display lock held)
// Its map before the card (31 Dec: asked for only once the card lay still in Messages, it came up to 1 s after): only one that is on
// the SD card, and only with room for the slide's pictures besides; else it comes as before, on its grey
void place_map_ready(const char *id)
{
    if (id[0] != 'm' || !strcmp(id, s_pic_id) || atomic_load(&s_task_on) || !mapbox_has(id)) return;
    portENTER_CRITICAL(&s_mux);
    const bool skip = !strcmp(id, s_fail_id) && now_ms() < s_fail_until;
    if (!skip) { strlcpy(s_job_map, id, sizeof(s_job_map)); s_job_r = EV_R; s_job_foot = s_job_ahead = true; }
    portEXIT_CRITICAL(&s_mux);
    if (!skip) kick();
}
static void place_strip(card_t *c);
static int sub_high(const lv_obj_t *l, const char *s);
static void drive_line(card_t *c)   // the drive into the room kept for it: nothing else on the card moves
{
    const int min = mapbox_drive(c->id);
    if (!min || (min > 0 && (!nav_still() || nav_chat_moving()))) return;
    if (min > 0) {
        char d[PLACE_SHORT_MAX], line[SUB_LINE];
        place_drive_words(d, sizeof(d), min);
        place_sub_words(line, sizeof(line), c->addr, d);
        const bool fits = sub_high(c->sub, line) <= c->sub_h;   // (hours on the road can be a line more: then not)
        if (fits) lv_label_set_text(c->sub, line);
        use_log("place card: drive time %s", fits ? "on it" : "here, no room on it");
    }
    c->sub = NULL;
}
// every LOOK_MS while cards exist: the newest card on screen has the one map, and only it asks; older ones keep their grey (31 Dec: with
// two different maps in view each took the other's away, 16 fetches a minute)
static void look_cb(lv_timer_t *t)
{
    (void)t;
    if (!nav_chat_open() || nav_sheet_busy() || cam_alert_showing() || atomic_load(&s_task_on)) return;
    for (int k = 0; k < CARDS; k++) {
        int i = (s_ncards - 1 - k + CARDS * 4) % CARDS;   // newest first
        card_t *c = &s_cards[i];
        if (!c->card || !c->id[0] || !lv_obj_is_visible(c->card)) continue;
        if (c->sub) drive_line(c);
        if (!strcmp(c->id, s_pic_id)) {
            if (c->top || !nav_still() || nav_chat_moving()) return;
            // the map is decoded and nothing moves: its strip, over the words. They and all below stay where they are, what is above goes up
            lv_obj_t *list = lv_obj_get_parent(lv_obj_get_parent(c->card));
            lv_area_t was, is;
            lv_obj_get_coords(c->col, &was);
            place_strip(c);
            lv_obj_update_layout(list);
            lv_obj_get_coords(c->col, &is);
            lv_obj_scroll_by_bounded(list, 0, was.y1 - is.y1, LV_ANIM_OFF);
            bind_pic();
            return;
        }
        if (c->ask[0]) { if (!mapbox_place(c->id, c->ask)) return; }   // on the glass, so wanted: words only till it's here
        else if (c->id[0] == 'm' && mapbox_coming(c->id)) return;      // on its way: its grey stays till it's here
        bool skip = false;
        portENTER_CRITICAL(&s_mux);
        if (!strcmp(c->id, s_fail_id) && now_ms() < s_fail_until) skip = true;
        else { strlcpy(s_job_map, c->id, sizeof(s_job_map)); s_job_r = c->r; s_job_foot = c->foot; s_job_ahead = false; }
        portEXIT_CRITICAL(&s_mux);
        if (!skip) kick();
        return;
    }
}
static void tap_cb(lv_event_t *e)
{
    card_t *c = find_card(lv_event_get_current_target(e));
    if (!c || !c->id[0] || cam_alert_showing() || (c->id[0] == 'm' && !mapbox_has(c->id))) return;   // Mac off: no map to open
    portENTER_CRITICAL(&s_mux);
    strlcpy(s_job_full, c->id, sizeof(s_job_full));
    memcpy(s_job_title, c->title, sizeof(s_job_title));
    memcpy(s_job_addr, c->addr, sizeof(s_job_addr));
    portEXIT_CRITICAL(&s_mux);
    kick();
}
static void delete_cb(lv_event_t *e)
{
    card_t *c = find_card(lv_event_get_current_target(e));
    if (!c) return;
    bool held = c->id[0] && !strcmp(c->id, s_pic_id);
    *c = (card_t){ 0 };
    bool any = false, same = false;
    for (int i = 0; i < CARDS; i++) {
        any |= s_cards[i].card != NULL;
        same |= s_cards[i].card && !strcmp(s_cards[i].id, s_pic_id);
    }
    if (held && !same && !watch_now_up()) unbind_all(true);   // its map is no card's now (nor made ahead for Now's)
    if (!any && s_look) { lv_timer_delete(s_look); s_look = NULL; }
}

static lv_obj_t *box(lv_obj_t *parent, int w, int h, int radius, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}
static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *s, int w)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, s);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(l, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    if (w > 0) {
        lv_obj_set_width(l, w);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    }
    return l;
}

// the map's strip, y px down the card: grey until its picture comes, the card's own corners at its top or (foot) its bottom
static void strip(lv_obj_t *card, int y, int r, bool foot, lv_obj_t **top, lv_obj_t **body)
{
    const int mid = PLACE_MAP_H - r;
    lv_obj_set_pos(box(card, CARD_W, 2 * r, r, PLACE_C_NOMAP), 0, foot ? y + PLACE_MAP_H - 2 * r : y);
    lv_obj_set_pos(box(card, CARD_W, mid, 0, PLACE_C_NOMAP), 0, foot ? y : y + r);
    lv_obj_t *part[2] = { lv_image_create(card), lv_image_create(card) };
    for (int i = 0; i < 2; i++) {
        lv_obj_set_pos(part[i], 0, y + (i ? foot ? 0 : r : foot ? mid : 0));
        lv_obj_set_size(part[i], CARD_W, i ? mid : r);
        lv_obj_remove_flag(part[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(part[i], LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    }
    *top = part[0];
    *body = part[1];
}
// Mapbox's logo as it came, every pixel: grey, so its R, G, B, A is LVGL's own B, G, R, A as well
const lv_image_dsc_t place_mapbox_logo = { .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888, .w = MAPBOX_LOGO_W, .h = MAPBOX_LOGO_H, .stride = MAPBOX_LOGO_W * 4 },
                                           .data_size = sizeof(MAPBOX_LOGO), .data = MAPBOX_LOGO };
static void credit(lv_obj_t *on)   // a strip of Mapbox's, at the top of on: the logo and the makers' names, in the middle of its foot (no corner and no round edge there)
{
    const int y = PLACE_MAP_H - 3 - lv_font_get_line_height(&inter_regular_15);
    lv_obj_align(text(on, &inter_regular_15, 0x55555A, MAPS_CREDIT, 0), LV_ALIGN_TOP_MID, 0, y);
    lv_obj_t *l = lv_image_create(on);
    lv_image_set_src(l, &place_mapbox_logo);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y - 2 - MAPBOX_LOGO_H);
}
static void remember(const card_t *now, const char *map)   // for its map and its tap (the oldest slot goes to a thirteenth card: its map then never comes)
{
    card_t *c = &s_cards[s_ncards++ % CARDS];
    if (c->card) {   // its pictures off it first: they may be the decoded map's, which outlives it
        if (c->top) lv_image_set_src(c->top, NULL);
        if (c->body) lv_image_set_src(c->body, NULL);
        lv_obj_remove_event_cb(c->card, delete_cb);
    }
    *c = *now;
    strlcpy(c->id, map, sizeof(c->id));
    lv_obj_add_event_cb(c->card, delete_cb, LV_EVENT_DELETE, NULL);
    if (*map && !strcmp(c->id, s_pic_id)) bind_pic();   // the history rebuilt with its map still decoded
    if (*map && !s_look) s_look = lv_timer_create(look_cb, LOOK_MS, NULL);
}

static void place_strip(card_t *c)   // the strip over the words, the pin badge on its edge; a tap opens the full-screen map
{
    lv_obj_t *card = c->card;
    strip(card, 0, c->r, false, &c->top, &c->body);   // grey until its picture comes, its top corners the bubble's
    if (c->ask[0]) credit(card);
    lv_obj_set_y(c->col, PLACE_MAP_H);
    // the pin badge over the strip's bottom-right, as the drawing's brush badge (LVGL's own GPS glyph)
    const int bd = BADGE + 2 * BADGE_RIM;
    lv_obj_t *badge = box(card, bd, bd, LV_RADIUS_CIRCLE, PLACE_C_BADGE);
    lv_obj_set_pos(badge, CARD_W - BADGE_IN - bd, PLACE_MAP_H - bd / 2);
    lv_obj_set_style_border_width(badge, BADGE_RIM, 0);
    lv_obj_set_style_border_color(badge, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_border_opa(badge, LV_OPA_COVER, 0);
    lv_obj_center(text(badge, &lv_font_montserrat_22, 0xFFFFFF, LV_SYMBOL_GPS, 0));
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(card, tap_cb, LV_EVENT_CLICKED, NULL);
}
static int sub_high(const lv_obj_t *l, const char *s)
{
    lv_point_t sz;
    lv_text_get_size(&sz, s, SUB_FONT, lv_obj_get_style_text_letter_space(l, 0), lv_obj_get_style_text_line_space(l, 0), CARD_W - 2 * PAD_H, LV_TEXT_FLAG_NONE);
    return sz.y;
}
lv_obj_t *place_card_create(lv_obj_t *parent, const char *json, int radius)
{
    place_t *p = heap_caps_malloc(sizeof(place_t), MALLOC_CAP_SPIRAM);   // (a few hundred bytes: off the LVGL task's stack)
    if (!p) return NULL;
    if (!place_parse(json, p)) { heap_caps_free(p); return NULL; }
    int r = radius;
    card_t c = { .r = r };
    // the Mac's map when it sent one; else Puffs' own, once it is here (look_cb)
    if (!p->map[0] && maps_place(p->name, p->addr, c.ask, sizeof(c.ask))) maps_id(p->map, 0, c.ask);
    const bool may = p->map[0] != 0, map = may && (!c.ask[0] || mapbox_has(p->map));
    lv_obj_t *card = box(parent, CARD_W, LV_SIZE_CONTENT, r, C_CARD);   // a Puffs bubble: white, its corners
    lv_obj_add_flag(card, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    // the words: name, "address · drive", hours, chips
    lv_obj_t *col = lv_obj_create(card);
    lv_obj_remove_style_all(col);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(col, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(col, CARD_W, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(col, PAD_H, 0);
    lv_obj_set_style_pad_top(col, PAD_TOP, 0);
    lv_obj_set_style_pad_bottom(col, PAD_BOTTOM, 0);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 3, 0);
    const int in = CARD_W - 2 * PAD_H;
    if (p->name[0]) text(col, &inter_semibold_24, C_INK, p->name, in - (may ? BADGE / 2 + BADGE_IN : 0));   // clear of the badge, there or to come: the words never wrap anew
    const int min = c.ask[0] && !p->drive[0] ? mapbox_drive(p->map) : -1;
    char line[SUB_LINE];
    if (min > 0) place_drive_words(p->drive, sizeof(p->drive), min);
    place_sub_line(line, sizeof(line), p);
    if (line[0] || !min) {
        lv_obj_t *l = text(col, SUB_FONT, PLACE_C_SUB, line, in);
        if (!min) {   // it may still come: its room is kept now, so the card never grows for it
            place_sub_words(line, sizeof(line), p->addr, "44 min drive");
            c.sub = l;
            c.sub_h = sub_high(l, line);
            lv_obj_set_style_min_height(l, c.sub_h, 0);
        }
    }
    if (p->hours[0]) text(col, &inter_regular_21, !strncmp(p->hours, "Open", 4) ? C_OPEN : PLACE_C_SUB, p->hours, in);
    if (p->nchips) {
        lv_obj_t *row = lv_obj_create(col);
        lv_obj_remove_style_all(row);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_set_size(row, in, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_column(row, 6, 0);
        lv_obj_set_style_pad_row(row, 6, 0);
        lv_obj_set_style_pad_top(row, 5, 0);
        for (int i = 0; i < p->nchips; i++) {
            lv_obj_t *chip = box(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT, LV_RADIUS_CIRCLE, PLACE_C_CHIP);
            lv_obj_set_style_pad_hor(chip, 11, 0);
            lv_obj_set_style_pad_ver(chip, 4, 0);
            text(chip, &inter_semibold_17, 0x1C1C1E, p->chips[i], 0);
        }
    }
    c.card = c.hit = card;
    c.col = col;
    if (map) place_strip(&c);
    place_title(c.title, sizeof(c.title), p);
    strlcpy(c.addr, p->addr, sizeof(c.addr));
    remember(&c, p->map);
    ESP_LOGI(TAG, "card: %s map, %d chips", map ? "with a" : "no", p->nchips);
    heap_caps_free(p);
    return card;
}

// ---- the calendar card (30 Dec): event_logic.h
#define EV_PAD_V  16
#define EV_PAD_H  20
#define EV_LINE   0xE3E3E8
// at most `lines` lines, each h high; what doesn't fit ends in "..."
static lv_obj_t *lines(lv_obj_t *col, const lv_font_t *f, uint32_t color, const char *s, int h, int most, int gap)
{
    const int w = CARD_W - 2 * EV_PAD_H, more = h - lv_font_get_line_height(f);
    lv_point_t sz;
    lv_text_get_size(&sz, s, f, 0, more, w, LV_TEXT_FLAG_NONE);
    lv_obj_t *l = text(col, f, color, s, w);
    lv_obj_set_style_text_line_space(l, more, 0);
    lv_obj_set_style_margin_top(l, gap, 0);
    if (sz.y + more > most * h) {
        lv_obj_set_height(l, most * h - more);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    }
    return l;
}
lv_obj_t *event_card_create(lv_obj_t *parent, const char *json)
{
    event_card_t *p = heap_caps_malloc(sizeof(event_card_t), MALLOC_CAP_SPIRAM);
    if (!p) return NULL;
    if (!event_parse(json, p)) { heap_caps_free(p); return NULL; }
    lv_obj_t *card = box(parent, CARD_W, LV_SIZE_CONTENT, EV_R, C_CARD), *col = box(card, CARD_W, LV_SIZE_CONTENT, 0, C_CARD);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_hor(col, EV_PAD_H, 0);
    lv_obj_set_style_pad_ver(col, EV_PAD_V, 0);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lines(col, &inter_semibold_20, EVENT_C_WHEN, p->when, 24, 1, 0);
    lines(col, &inter_bold_26, C_INK, p->title, 31, 2, 2);
    if (p->place[0]) lines(col, &inter_semibold_20, C_INK, p->place, 24, 2, 8);
    if (p->street[0]) lines(col, &inter_regular_19, PLACE_C_SUB, p->street, 24, 2, p->place[0] ? 0 : 8);
    if (p->nchips) {
        lv_obj_t *row = box(col, CARD_W - 2 * EV_PAD_H, LV_SIZE_CONTENT, 0, C_CARD);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_gap(row, 6, 0);
        lv_obj_set_style_margin_top(row, 10, 0);
        for (int i = 0; i < p->nchips; i++) {
            lv_obj_t *chip = box(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT, LV_RADIUS_CIRCLE, EVENT_C_CHIP);
            lv_obj_set_style_pad_hor(chip, 11, 0);
            lv_obj_set_style_pad_ver(chip, 4, 0);
            text(chip, &inter_semibold_17, 0x1C1C1E, p->chips[i], 0);
        }
    }
    if (p->notes[0]) {
        lv_obj_set_style_margin_top(box(col, CARD_W - 2 * EV_PAD_H, 1, 0, EV_LINE), 12, 0);
        lines(col, &inter_regular_19, 0x3A3A3C, p->notes, 24, 4, 10);
    }
    card_t c = { .card = card, .r = EV_R, .foot = true };
    if (p->map[0] == 'm' && !mapbox_has(p->map) && !mapbox_coming(p->map)) p->map[0] = 0;   // its event is over: words only
    if (p->map[0]) {   // at the foot, its place there from the start: the card never grows
        const bool own = p->map[0] == 'm';
        lv_obj_update_layout(card);
        const int y = lv_obj_get_height(col);
        strip(card, y, EV_R, true, &c.top, &c.body);
        c.hit = box(card, CARD_W, PLACE_MAP_H, 0, C_CARD);
        lv_obj_set_style_bg_opa(c.hit, LV_OPA_TRANSP, 0);
        lv_obj_set_pos(c.hit, 0, y);
        lv_obj_add_flag(c.hit, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c.hit, tap_cb, LV_EVENT_SHORT_CLICKED, NULL);
        if (own) credit(c.hit);
        lv_obj_set_pos(box(card, 1, PLACE_FOOT, 0, C_CARD), CARD_W / 2, y + PLACE_MAP_H);   // the card goes on below it
        snprintf(c.title, sizeof(c.title), "%s%s%s", p->place, p->place[0] && p->street[0] ? " \xC2\xB7 " : "", p->street);
        strlcpy(c.addr, p->addr, sizeof(c.addr));
    }
    remember(&c, p->map);
    use_log("event card: %s, %d chips%s", p->map[0] ? "with its map" : "words only", p->nchips, p->notes[0] ? ", notes" : "");   // never which
    heap_caps_free(p);
    return card;
}
