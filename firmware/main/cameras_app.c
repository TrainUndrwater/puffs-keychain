// The Cameras app: see cameras_app.h.
#include "cameras_app.h"
#include "camplay.h"
#include "cam_alert.h"
#include "cam_alert_logic.h"
#include "ui_card.h"
#include "ui_press.h"
#include "watch.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "cJSON.h"
#include "bsp/esp-bsp.h"
#include "misc/cache/instance/lv_image_cache.h"

LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_regular_17);
LV_FONT_DECLARE(inter_semibold_16);

static const char *TAG = "cameras";

#define CAMS_N   4
#define TODAY_N  8
#define TILE_W   160      // puffs_cameras TILE_W x TILE_H, corners rounded there on black
#define TILE_H   96
#define THUMB    72
enum { PG_TODAY, PG_SET, PG_N };   // the camera grid went (owner's card, 18 Dec 9:40 PM: "pointless")
static const char *const SET_KEY[] = { "fullscreen", "hide_family", "deliveries_only", "quiet" };
static const char *const SET_NAME[] = { "Full screen alerts", "Hide family", "Deliveries only", "Quiet hours" };
static const char *const SET_SUB[] = { "30 s, only when awake", "Faces stay on the Mac", "Skip strangers, show couriers", "9:30 PM to 7 AM, alerts wait" };
#define SET_N 4

typedef struct { char name[32], pic[24]; int ago, muted; } cam_t;
typedef struct { char id[24], where[32], line[128]; long at; bool pic; } ev_t;
typedef struct {
    cam_t cam[CAMS_N]; int ncam;
    ev_t ev[TODAY_N]; int nev;
    int family, paused;
    bool set[SET_N];
    uint16_t *tile[CAMS_N], *thumb[TODAY_N];   // PSRAM, owned by whoever holds this
} data_t;

static lv_obj_t *s_panel, *s_pages, *s_page[PG_N], *s_dots[PG_N];
static int s_cur;
static data_t *s_d;                                     // on screen (UI side, display lock)
static lv_image_dsc_t s_tile_dsc[CAMS_N], s_thumb_dsc[TODAY_N];
static QueueHandle_t s_q;
typedef struct { char path[96]; int kind; char id[24], where[32], line[128]; } job_t;   // 0 load, 1 act, 2 replay
static volatile bool s_open;

// ------------------------------------------------------------------ data
static void data_free(data_t *d)
{
    if (!d) return;
    for (int i = 0; i < CAMS_N; i++) if (d->tile[i]) heap_caps_free(d->tile[i]);
    for (int i = 0; i < TODAY_N; i++) if (d->thumb[i]) heap_caps_free(d->thumb[i]);
    heap_caps_free(d);
}

static void str(char *dst, size_t n, const cJSON *j) { snprintf(dst, n, "%s", cJSON_IsString(j) ? j->valuestring : ""); }
static int num(const cJSON *j, int d) { return cJSON_IsNumber(j) ? j->valueint : d; }

static bool parse(data_t *d, const char *buf)
{
    cJSON *j = cJSON_Parse(buf);
    if (!j) return false;
    const cJSON *it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(j, "cameras")) {
        if (d->ncam >= CAMS_N) break;
        cam_t *c = &d->cam[d->ncam++];
        str(c->name, sizeof(c->name), cJSON_GetObjectItem(it, "name"));
        str(c->pic, sizeof(c->pic), cJSON_GetObjectItem(it, "pic"));
        c->ago = num(cJSON_GetObjectItem(it, "ago_min"), -1);
        c->muted = num(cJSON_GetObjectItem(it, "muted_min"), 0);
    }
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(j, "today")) {
        if (d->nev >= TODAY_N) break;
        ev_t *e = &d->ev[d->nev++];
        str(e->id, sizeof(e->id), cJSON_GetObjectItem(it, "id"));
        str(e->where, sizeof(e->where), cJSON_GetObjectItem(it, "where"));
        str(e->line, sizeof(e->line), cJSON_GetObjectItem(it, "line"));
        const cJSON *at = cJSON_GetObjectItem(it, "at");
        e->at = cJSON_IsNumber(at) ? (long)at->valuedouble : 0;
        e->pic = cJSON_IsTrue(cJSON_GetObjectItem(it, "pic"));
    }
    d->family = num(cJSON_GetObjectItem(j, "family_hidden"), 0);
    d->paused = num(cJSON_GetObjectItem(j, "paused_min"), 0);
    const cJSON *st = cJSON_GetObjectItem(j, "settings");
    for (int i = 0; i < SET_N; i++) d->set[i] = cJSON_IsTrue(cJSON_GetObjectItem(st, SET_KEY[i]));
    cJSON_Delete(j);
    return true;
}

static uint16_t *fetch_px(const char *id, const char *size, int bytes)
{
    if (!*id || !cam_alert_id_ok(id)) return NULL;
    char *px = heap_caps_malloc(bytes + 1, MALLOC_CAP_SPIRAM);
    if (!px) return NULL;
    char path[72];
    snprintf(path, sizeof(path), "/camera/frame?id=%s&%s", id, size);
    if (watch_request(path, false, px, bytes + 1, 6000) != bytes) { heap_caps_free(px); return NULL; }
    return (uint16_t *)px;
}

// ------------------------------------------------------------------ UI
static lv_obj_t *label(lv_obj_t *p, const lv_font_t *f, uint32_t col, const char *t)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_label_set_text(l, t);
    return l;
}
static lv_obj_t *plain(lv_obj_t *p)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}
static void title(lv_obj_t *pg, const char *t)
{
    lv_obj_t *l = label(pg, &inter_semibold_26, 0xFFFFFF, t);
    lv_obj_set_style_margin_bottom(l, 14, 0);
}
static void set_dsc(lv_image_dsc_t *d, const uint16_t *px, int w, int h)
{
    lv_image_cache_drop(d);
    *d = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = w, .h = h, .stride = w * 2 },
                           .data_size = w * h * 2, .data = (const uint8_t *)px };
}

static void post(int kind, const char *path, const char *id, const char *where, const char *line)
{
    job_t j = { .kind = kind };
    snprintf(j.path, sizeof(j.path), "%s", path ? path : "");
    snprintf(j.id, sizeof(j.id), "%s", id ? id : "");
    snprintf(j.where, sizeof(j.where), "%s", where ? where : "");
    snprintf(j.line, sizeof(j.line), "%s", line ? line : "");
    if (s_q) xQueueSend(s_q, &j, 0);
}


static void mute_cb(lv_event_t *e)   // a camera's row in Settings: mute it for an hour, or unmute
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (!s_d || i >= s_d->ncam) return;
    char path[48];
    snprintf(path, sizeof(path), "/camera/mute?i=%d&min=%d", i, s_d->cam[i].muted ? 0 : 60);
    post(1, path, NULL, NULL, NULL);
}
static void pause_cb(lv_event_t *e)
{
    (void)e;
    char path[40];
    snprintf(path, sizeof(path), "/camera/pause?min=%d", s_d && s_d->paused ? 0 : 60);
    post(1, path, NULL, NULL, NULL);
}
static void event_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_d && i < s_d->nev) post(2, NULL, s_d->ev[i].id, s_d->ev[i].where, s_d->ev[i].line);
}
static void set_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    lv_obj_t *sw = lv_obj_get_user_data(lv_event_get_current_target(e));
    bool on = !lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    else lv_obj_remove_state(sw, LV_STATE_CHECKED);
    if (s_d) s_d->set[i] = on;
    char path[64];
    snprintf(path, sizeof(path), "/camera/settings?k=%s&on=%d", SET_KEY[i], on);
    post(1, path, NULL, NULL, NULL);
}

// A camera's name, short (owner's photos, 18 Dec 9:35 and 9:37 PM, "Overlapping text"): the Home
// app's "2. " goes, and "Camera" at the end (this is the Cameras app): "Front Yard"
static const char *short_name(const char *nm, char *buf, size_t n)
{
    if (nm[0] >= '0' && nm[0] <= '9' && nm[1] == '.' && nm[2] == ' ') nm += 3;
    snprintf(buf, n, "%s", nm);
    size_t L = strlen(buf);
    if (L > 7 && !strcasecmp(buf + L - 7, " camera")) buf[L - 7] = 0;
    return buf;
}

static void fill_today(lv_obj_t *pg)
{
    title(pg, "Today");
    if (!s_d) return;
    if (!s_d->nev) {
        lv_obj_t *l = label(pg, &inter_semibold_20, 0x8E8E93, "Nothing yet today");
        lv_obj_set_style_margin_top(l, 30, 0);
    }
    time_t now = time(NULL);
    struct tm tn, te;
    localtime_r(&now, &tn);
    char age[24];
    for (int i = 0; i < s_d->nev; i++) {
        ev_t *e = &s_d->ev[i];
        lv_obj_t *c = ui_card_create(pg, 386);
        lv_obj_set_style_margin_bottom(c, UI_CARD_GAP, 0);
        time_t at = e->at;
        localtime_r(&at, &te);
        ui_card_set_main(c, e->line);
        if (s_d->thumb[i]) {
            ui_card_set_lead(c, 20 + THUMB + 12);
            set_dsc(&s_thumb_dsc[i], s_d->thumb[i], THUMB, THUMB);
            lv_obj_t *im = lv_image_create(ui_card_lead(c));
            lv_image_set_src(im, &s_thumb_dsc[i]);
            lv_obj_align(im, LV_ALIGN_LEFT_MID, 14, 0);
            lv_obj_add_flag(im, LV_OBJ_FLAG_EVENT_BUBBLE);
        }
        char wb[48];   // after the lead: the top line's width follows the column's
        ui_card_set_top(c, short_name(e->where, wb, sizeof(wb)), ui_card_age(&te, &tn, age, sizeof(age)));
        lv_obj_add_flag(c, LV_OBJ_FLAG_GESTURE_BUBBLE);
        ui_press_add_then(c, event_cb, (void *)(intptr_t)i);
    }
    if (s_d->family) {
        char b[48];
        snprintf(b, sizeof(b), "%d family sighting%s hidden", s_d->family, s_d->family == 1 ? "" : "s");
        lv_obj_t *l = label(pg, &inter_semibold_16, 0x8E8E93, b);
        lv_obj_set_style_margin_top(l, 6, 0);
    }
}

static void fill_set(lv_obj_t *pg)
{
    title(pg, "Settings");
    for (int i = 0; i < SET_N; i++) {
        lv_obj_t *c = ui_card_create(pg, 386);
        lv_obj_set_style_margin_bottom(c, 10, 0);
        ui_card_set_main(c, SET_NAME[i]);
        ui_card_set_sub(c, SET_SUB[i]);
        lv_obj_t *sw = lv_switch_create(c);
        lv_obj_set_size(sw, 56, 32);
        lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -18, 0);
        lv_obj_set_style_bg_color(sw, lv_color_hex(0x39393D), 0);
        lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(sw, lv_color_hex(0x39393D), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sw, lv_color_hex(0x34C759), LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_set_style_bg_color(sw, lv_color_hex(0xFFFFFD), LV_PART_KNOB);
        lv_obj_set_style_pad_all(sw, -3, LV_PART_KNOB);
        lv_obj_set_style_anim_duration(sw, 120, 0);
        lv_obj_remove_flag(sw, LV_OBJ_FLAG_CLICKABLE);   // the whole card is the switch
        if (s_d && s_d->set[i]) lv_obj_add_state(sw, LV_STATE_CHECKED);
        ui_card_set_trail(c, 56 + 18 + 18);
        lv_obj_set_user_data(c, sw);
        lv_obj_add_flag(c, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(c, set_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    // what the camera grid held (gone, owner's card 18 Dec 9:40 PM): mute one camera for an hour,
    // or all of them
    if (!s_d || !s_d->ncam) return;
    char b[48], nb[48];
    for (int i = 0; i < s_d->ncam; i++) {
        cam_t *c = &s_d->cam[i];
        lv_obj_t *k = ui_card_create(pg, 386);
        lv_obj_set_style_margin_bottom(k, 10, 0);
        ui_card_set_main(k, short_name(c->name, nb, sizeof(nb)));
        if (c->muted) snprintf(b, sizeof(b), "Muted %d min \xc2\xb7 tap to unmute", c->muted);
        else snprintf(b, sizeof(b), "Tap to mute for 1 h");
        ui_card_set_sub(k, b);
        if (c->muted) lv_obj_set_style_text_color(ui_card_sub_label(k), lv_color_hex(0xFF9F0A), 0);
        lv_obj_add_flag(k, LV_OBJ_FLAG_GESTURE_BUBBLE);
        ui_press_add_then(k, mute_cb, (void *)(intptr_t)i);
    }
    lv_obj_t *p = plain(pg);
    lv_obj_set_size(p, LV_SIZE_CONTENT, 48);
    lv_obj_set_style_pad_hor(p, 22, 0);
    lv_obj_set_style_radius(p, 24, 0);
    lv_obj_set_style_bg_color(p, lv_color_hex(0x3A3A3C), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_margin_top(p, 6, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
    if (s_d->paused) snprintf(b, sizeof(b), "Paused %d min - Resume", s_d->paused);
    else snprintf(b, sizeof(b), "Pause all 1 h");
    lv_obj_center(label(p, &inter_semibold_20, 0xFFFFFF, b));
    ui_press_add_then(p, pause_cb, NULL);
}

static void fill(int k)   // display lock held
{
    lv_obj_clean(s_page[k]);
    if (k == PG_TODAY) fill_today(s_page[k]);
    else fill_set(s_page[k]);
}

static void show(int k)
{
    s_cur = k;
    for (int i = 0; i < PG_N; i++) {
        if (i == k) lv_obj_remove_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_opa(s_dots[i], i == k ? LV_OPA_COVER : LV_OPA_40, 0);
    }
    lv_obj_scroll_to_y(s_pages, 0, LV_ANIM_OFF);
}

static void gesture_cb(lv_event_t *e)
{
    (void)e;
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
    if (d == LV_DIR_LEFT && s_cur < PG_N - 1) show(s_cur + 1);
    else if (d == LV_DIR_RIGHT && s_cur > 0) show(s_cur - 1);
}

// ------------------------------------------------------------------ worker
static void worker(void *arg)
{
    (void)arg;
    #define CBUF 6144
    char *buf = heap_caps_malloc(CBUF, MALLOC_CAP_SPIRAM);
    job_t j;
    for (;;) {
        if (xQueueReceive(s_q, &j, portMAX_DELAY) != pdTRUE || !buf) continue;
        if (j.kind == 1) {   // a switch or a mute, then the pages again
            watch_request(j.path, true, buf, CBUF, 6000);
            j.kind = 0;
        }
        if (j.kind == 2) {   // a Today row tapped: the camera player itself (owner, 19 Dec 12:51 PM: "This
            // should play the video"; and Tell Puffs there, to teach it). It loops, has Tell Puffs and
            // the grabber into Messages; a tap closes it back to the app.
            uint16_t *px = watch_camera_still(j.id);   // the sharp still (none for clips from before 18 Dec evening)
            cam_alert_play(j.id, j.where, j.line, px);
            camplay_cache(j.id);   // its clip onto the card if it isn't yet: the player starts it once there
            continue;
        }
        if (!s_open) continue;
        data_t *d = heap_caps_calloc(1, sizeof(data_t), MALLOC_CAP_SPIRAM);
        if (!d) continue;
        if (watch_request("/camera/app", false, buf, CBUF, 6000) <= 0 || !parse(d, buf)) {
            ESP_LOGW(TAG, "the Mac didn't answer /camera/app");
            heap_caps_free(d);
            continue;
        }
        for (int i = 0; i < d->nev && s_open; i++) if (d->ev[i].pic) d->thumb[i] = fetch_px(d->ev[i].id, "s=thumb", THUMB * THUMB * 2);
        bsp_display_lock(-1);
        if (s_open) {
            data_t *old = s_d;
            s_d = d;
            d = NULL;
            for (int k = 0; k < PG_N; k++) fill(k);   // the old pictures are off screen now
            data_free(old);
            show(s_cur);
        }
        bsp_display_unlock();
        data_free(d);
    }
}

// ------------------------------------------------------------------ nav.c's side
void camapp_build(lv_obj_t *panel)
{
    s_panel = panel;
    lv_obj_set_style_bg_color(panel, lv_color_black(), 0);
    s_pages = plain(panel);
    lv_obj_set_size(s_pages, 466, 466);
    lv_obj_add_flag(s_pages, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM);
    lv_obj_remove_flag(s_pages, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(s_pages, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_pages, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(s_pages, gesture_cb, LV_EVENT_GESTURE, NULL);
    for (int k = 0; k < PG_N; k++) {
        lv_obj_t *pg = plain(s_pages);
        lv_obj_set_size(pg, 466, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_top(pg, 36, 0);
        lv_obj_set_style_pad_bottom(pg, 80, 0);
        lv_obj_set_flex_flow(pg, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(pg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_flag(pg, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        s_page[k] = pg;
    }
    lv_obj_t *dots = plain(panel);   // which page: three dots at the bottom
    lv_obj_set_size(dots, 60, 10);
    lv_obj_align(dots, LV_ALIGN_BOTTOM_MID, 0, -50);
    lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(dots, 10, 0);
    lv_obj_remove_flag(dots, LV_OBJ_FLAG_CLICKABLE);
    for (int k = 0; k < PG_N; k++) {
        s_dots[k] = plain(dots);
        lv_obj_set_size(s_dots[k], 8, 8);
        lv_obj_set_style_radius(s_dots[k], 4, 0);
        lv_obj_set_style_bg_color(s_dots[k], lv_color_white(), 0);
    }
    lv_obj_t *strip = plain(panel);   // swipe up from the bottom closes it, as every app
    lv_obj_set_size(strip, 466, 466 - 392);
    lv_obj_set_pos(strip, 0, 392);
    lv_obj_add_flag(strip, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    s_q = xQueueCreate(4, sizeof(job_t));
    xTaskCreatePinnedToCoreWithCaps(worker, "cameras", 6144, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM);
}

void camapp_shown(void)
{
    s_open = true;
    for (int k = 0; k < PG_N; k++) fill(k);
    show(PG_TODAY);
    post(0, NULL, NULL, NULL, NULL);
}

void camapp_hidden(void)
{
    s_open = false;
    for (int k = 0; k < PG_N; k++) lv_obj_clean(s_page[k]);
    for (int i = 0; i < CAMS_N; i++) lv_image_cache_drop(&s_tile_dsc[i]);
    for (int i = 0; i < TODAY_N; i++) lv_image_cache_drop(&s_thumb_dsc[i]);
    data_free(s_d);
    s_d = NULL;
}
