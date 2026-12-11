// music.c: the Music app (Sonos, through the Mac bridge). See music.h.
// Approved mockup: firmware/mockups/sonos-music-v2.png (owner, 11 Dec 7:36).
#include "music.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "cJSON.h"
#include "bsp/esp-bsp.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "gesture_physics.h"
#include "nav.h"
#include "sync.h"
#include "talk.h"
#include "app.h"

static const char *TAG = "music";

LV_FONT_DECLARE(inter_bold_28);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_semibold_17);
LV_FONT_DECLARE(inter_semibold_15);
LV_FONT_DECLARE(inter_regular_17);
LV_FONT_DECLARE(inter_regular_15);

#define COL_GREY    0x8E8E93
#define COL_ROW     0x1C1C1E
#define COL_CHIP    0x2C2C2E
#define COL_TRACK   0x48484A
#define COL_GREEN   0x30D158   // the selected room's check (every yes is green)
#define COL_APPLE   0xFA2D48   // Apple Music's pink
#define COL_SPOTIFY 0x1DB954   // Spotify's green
#define PAGE_W      466
#define PAGES       3
enum { PG_SPEAKERS = 0, PG_NOW = 1, PG_RECENT = 2 };
#define ART_N   140
#define THUMB_N 64
#define BG_N    156            // the backdrop: blurred and dimmed on the Mac, drawn 3x
#define MAX_ROOMS 10
#define MAX_REC   16

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// ------------------------------------------------------------------ data (worker <-> UI, under s_mu)
typedef struct { char name[40], line[64], with[40]; bool playing, selected; } mroom_t;
typedef struct { char id[12], title[64], kind[10], service[10], art[16], ago[16]; bool playing; } mrec_t;
typedef struct {
    bool ok, shuffle;
    char room[40], title[80], artist[64], container[64], art[16], state[10], repeat[4], error[64];
    int volume;
} mnow_t;
typedef struct {
    mnow_t now;
    mroom_t rooms[MAX_ROOMS];
    int nr;
    bool everywhere, any_playing;
    mrec_t rec[MAX_REC];
    int nrec;
    char rec_room[40];
    bool fresh_now, fresh_rec;
} mdata_t;
static mdata_t *s_d;             // PSRAM
static SemaphoreHandle_t s_mu;
static volatile bool s_open;      // the panel is up: poll now-playing, fetch pictures
static volatile bool s_want_open; // a wake found music playing: open it (music_tick)
static volatile bool s_vol_held;  // the volume slider is under a finger: no refresh under it

// pictures fetched by the worker, handed to the UI (music_tick) through these slots
typedef struct { char id[16]; int n; uint16_t *px; bool card; } mpic_t;
#define INBOX 6
static mpic_t s_inbox[INBOX];

// ------------------------------------------------------------------ http (as watch.c)
static esp_http_client_handle_t client(const char *path, esp_http_client_method_t m, int timeout,
                                       bool body, sync_seal_t **seal)
{
    char url[220];
    snprintf(url, sizeof(url), "%s%s", sync_bridge_url(), path);
    esp_http_client_config_t cfg = { .url = url, .method = m, .timeout_ms = timeout, .buffer_size = 2048 };
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    sync_http_auth(c, m, url, body, seal);
    return c;
}

// GET or POST (no body). Returns bytes read, -1 on failure.
static int request(const char *path, esp_http_client_method_t m, char *out, int cap, int timeout)
{
    sync_seal_t *seal = NULL;
    esp_http_client_handle_t c = client(path, m, timeout, false, &seal);
    if (!c) return -1;
    int got = -1;
    if (esp_http_client_open(c, 0) == ESP_OK && sync_http_write(c, seal, NULL, 0, true)) {
        if (esp_http_client_fetch_headers(c) >= 0 && esp_http_client_get_status_code(c) == 200) {
            got = 0;
            int k;
            while (got < cap - 1 && (k = sync_http_read(c, seal, out + got, cap - 1 - got)) > 0) got += k;
            out[got] = 0;
            if (!sync_http_complete(seal) && got < cap - 1) got = -1;
        }
    }
    esp_http_client_cleanup(c);
    sync_http_done(&seal);
    return got;
}

static void copy_str(char *dst, size_t n, const cJSON *j) { snprintf(dst, n, "%s", cJSON_IsString(j) ? j->valuestring : ""); }
#define JS(o, k) cJSON_GetObjectItem((o), (k))

static void parse_now(const cJSON *n)
{
    mnow_t *w = &s_d->now;
    w->ok = cJSON_IsTrue(JS(n, "ok"));
    copy_str(w->room, sizeof(w->room), JS(n, "room"));
    copy_str(w->title, sizeof(w->title), JS(n, "title"));
    copy_str(w->artist, sizeof(w->artist), JS(n, "artist"));
    copy_str(w->container, sizeof(w->container), JS(n, "container"));
    copy_str(w->art, sizeof(w->art), JS(n, "art"));
    copy_str(w->state, sizeof(w->state), JS(n, "state"));
    copy_str(w->repeat, sizeof(w->repeat), JS(n, "repeat"));
    copy_str(w->error, sizeof(w->error), JS(n, "error"));
    w->shuffle = cJSON_IsTrue(JS(n, "shuffle"));
    const cJSON *v = JS(n, "volume");
    if (!s_vol_held) w->volume = cJSON_IsNumber(v) ? v->valueint : 0;
}

// the answer to GET /music and every POST: {now, rooms, everywhere, any_playing}
static bool parse_summary(const char *buf)
{
    cJSON *j = cJSON_Parse(buf);
    if (!j) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const cJSON *now = JS(j, "now"), *it;
    if (now) parse_now(now);
    else if (JS(j, "error")) { s_d->now.ok = false; copy_str(s_d->now.error, sizeof(s_d->now.error), JS(j, "error")); }
    if (JS(j, "rooms")) {
        s_d->nr = 0;
        cJSON_ArrayForEach(it, JS(j, "rooms")) {
            if (s_d->nr >= MAX_ROOMS) break;
            mroom_t *r = &s_d->rooms[s_d->nr++];
            copy_str(r->name, sizeof(r->name), JS(it, "name"));
            copy_str(r->line, sizeof(r->line), JS(it, "line"));
            copy_str(r->with, sizeof(r->with), JS(it, "with"));
            r->playing = cJSON_IsTrue(JS(it, "playing"));
            r->selected = cJSON_IsTrue(JS(it, "selected"));
        }
        s_d->everywhere = cJSON_IsTrue(JS(j, "everywhere"));
    }
    s_d->any_playing = cJSON_IsTrue(JS(j, "any_playing")) || (now && !strcmp(s_d->now.state, "playing"));
    s_d->fresh_now = true;
    xSemaphoreGive(s_mu);
    cJSON_Delete(j);
    return true;
}

static void parse_recents(const char *buf)
{
    cJSON *j = cJSON_Parse(buf);
    if (!j) return;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    copy_str(s_d->rec_room, sizeof(s_d->rec_room), JS(j, "room"));
    s_d->nrec = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, JS(j, "items")) {
        if (s_d->nrec >= MAX_REC) break;
        mrec_t *r = &s_d->rec[s_d->nrec++];
        copy_str(r->id, sizeof(r->id), JS(it, "id"));
        copy_str(r->title, sizeof(r->title), JS(it, "title"));
        copy_str(r->kind, sizeof(r->kind), JS(it, "kind"));
        copy_str(r->service, sizeof(r->service), JS(it, "service"));
        copy_str(r->art, sizeof(r->art), JS(it, "art"));
        copy_str(r->ago, sizeof(r->ago), JS(it, "ago"));
        r->playing = cJSON_IsTrue(JS(it, "playing"));
    }
    s_d->fresh_rec = true;
    xSemaphoreGive(s_mu);
    cJSON_Delete(j);
}

// ------------------------------------------------------------------ worker
typedef enum { J_STATE, J_RECENTS, J_ACT, J_PLAY, J_ROOM, J_WAKE, J_CARD } jkind_t;
typedef struct { jkind_t k; char a[16]; char v[44]; } job_t;
static QueueHandle_t s_q;

static void post_job(jkind_t k, const char *a, const char *v)
{
    job_t j = { .k = k };
    snprintf(j.a, sizeof(j.a), "%s", a ? a : "");
    snprintf(j.v, sizeof(j.v), "%s", v ? v : "");
    if (s_q && xQueueSend(s_q, &j, 0) != pdTRUE) ESP_LOGW(TAG, "busy: job %d dropped", k);
}

static void url_encode(char *dst, size_t n, const char *src)
{
    size_t o = 0;
    for (; *src && o + 4 < n; src++) {
        unsigned char c = (unsigned char)*src;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')
            dst[o++] = c;
        else o += snprintf(dst + o, n - o, "%%%02X", c);
    }
    dst[o] = 0;
}

// one picture from the bridge (RGB565, n x n) into the inbox for the UI
static bool fetch_pic(const char *id, const char *size, int n, bool card)
{
    if (!*id) return false;
    int bytes = n * n * 2;
    char *px = heap_caps_malloc(bytes + 1, MALLOC_CAP_SPIRAM);
    if (!px) return false;
    char path[64];
    snprintf(path, sizeof(path), "/music/art?id=%s&s=%s", id, size);
    int got = request(path, HTTP_METHOD_GET, px, bytes + 1, 6000);
    if (got != bytes) { heap_caps_free(px); return false; }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int slot = -1;
    for (int i = 0; i < INBOX; i++) if (!s_inbox[i].px) { slot = i; break; }
    if (slot >= 0) s_inbox[slot] = (mpic_t){ .n = n, .px = (uint16_t *)px, .card = card };
    if (slot >= 0) snprintf(s_inbox[slot].id, sizeof(s_inbox[slot].id), "%s", id);
    xSemaphoreGive(s_mu);
    if (slot < 0) heap_caps_free(px);
    return slot >= 0;
}

// what the UI has (or is getting): the worker asks for each picture once
static char s_have_art[16], s_have_bg[16];
#define WANT_THUMBS MAX_REC
static char s_have_thumb[WANT_THUMBS][16];

static void worker(void *arg)
{
    #define MBUF 12288
    char *buf = heap_caps_malloc(MBUF, MALLOC_CAP_SPIRAM);
    job_t j;
    int64_t next_state = 0;
    for (;;) {
        bool got_job = xQueueReceive(s_q, &j, pdMS_TO_TICKS(250)) == pdTRUE;
        if (!sync_connected()) continue;
        char path[160], enc[100];
        if (got_job) {
            int n = -1;
            switch (j.k) {
            case J_STATE:
            case J_WAKE:
                n = request("/music", HTTP_METHOD_GET, buf, MBUF, j.k == J_WAKE ? 2500 : 5000);
                if (n > 0 && parse_summary(buf) && j.k == J_WAKE && s_d->any_playing) {
                    ESP_LOGI(TAG, "woke with music playing: Now playing");
                    s_want_open = true;
                }
                break;
            case J_RECENTS:
                n = request("/music/recents", HTTP_METHOD_GET, buf, MBUF, 6000);
                if (n > 0) parse_recents(buf);
                break;
            case J_ACT:
                snprintf(path, sizeof(path), "/music/act?a=%s&v=%s", j.a, j.v);
                n = request(path, HTTP_METHOD_POST, buf, MBUF, 6000);
                if (n > 0) parse_summary(buf);
                break;
            case J_PLAY:
                snprintf(path, sizeof(path), "/music/play?id=%s", j.v);
                n = request(path, HTTP_METHOD_POST, buf, MBUF, 8000);
                if (n > 0) parse_summary(buf);
                post_job(J_RECENTS, NULL, NULL);
                break;
            case J_ROOM:
                url_encode(enc, sizeof(enc), j.v);
                snprintf(path, sizeof(path), !strcmp(j.a, "everywhere") ? "/music/room?everywhere=1" : "/music/room?name=%s", enc);
                n = request(path, HTTP_METHOD_POST, buf, MBUF, 8000);
                if (n > 0) parse_summary(buf);
                post_job(J_RECENTS, NULL, NULL);   // "Tap to play in <room>"
                break;
            case J_CARD:
                fetch_pic(j.v, "64", THUMB_N, true);
                break;
            }
            if (n <= 0 && j.k != J_CARD && j.k != J_WAKE) ESP_LOGW(TAG, "bridge didn't answer (job %d)", j.k);
            if (j.k != J_CARD) next_state = now_ms() + 3000;
            continue;
        }
        if (!s_open) continue;
        if (now_ms() >= next_state && !talk_busy()) {   // now playing, every few seconds while it's up
            next_state = now_ms() + 3000;
            if (request("/music", HTTP_METHOD_GET, buf, MBUF, 5000) > 0) parse_summary(buf);
        }
        // pictures: the art, the backdrop, then the Recent thumbnails, one per pass
        char want[16];
        xSemaphoreTake(s_mu, portMAX_DELAY);
        snprintf(want, sizeof(want), "%s", s_d->now.art);
        xSemaphoreGive(s_mu);
        if (*want && strcmp(want, s_have_art)) {
            snprintf(s_have_art, sizeof(s_have_art), "%s", want);
            if (!fetch_pic(want, "140", ART_N, false)) s_have_art[0] = 0;
            continue;
        }
        if (*want && strcmp(want, s_have_bg)) {
            snprintf(s_have_bg, sizeof(s_have_bg), "%s", want);
            char id[20];
            snprintf(id, sizeof(id), "%s", want);
            if (!fetch_pic(id, "bg", BG_N, false)) s_have_bg[0] = 0;
            continue;
        }
        for (int i = 0; i < WANT_THUMBS; i++) {
            xSemaphoreTake(s_mu, portMAX_DELAY);
            if (i < s_d->nrec) snprintf(want, sizeof(want), "%s", s_d->rec[i].art);
            else want[0] = 0;
            xSemaphoreGive(s_mu);
            if (!*want) continue;
            bool have = false;
            for (int k = 0; k < WANT_THUMBS; k++) if (!strcmp(s_have_thumb[k], want)) { have = true; break; }
            if (have) continue;
            int slot = i;
            snprintf(s_have_thumb[slot], sizeof(s_have_thumb[slot]), "%s", want);
            if (!fetch_pic(want, "64", THUMB_N, false)) s_have_thumb[slot][0] = 0;
            break;
        }
    }
}

// ------------------------------------------------------------------ UI helpers
static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}
static lv_obj_t *box(lv_obj_t *parent, int w, int h, int radius, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}
static void at(lv_obj_t *o, int cx, int cy) { lv_obj_align(o, LV_ALIGN_CENTER, cx - 233, cy - 233); }
static void hide(lv_obj_t *o, bool h) { if (o) { if (h) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); } }
static void set_text(lv_obj_t *l, const char *t) { if (l && strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t); }

// Every button here presses the same way (local, as the brief asks: General Firmware
// moves all screens onto one shared helper later): in to ~88% while held, then a
// springy pop back. Drawn size, not a scale transform (watch.c: a scaled widget
// tore at its left side mid-bounce).
static void press_exec(void *o, int32_t v)
{
    int32_t w = lv_obj_get_width(o), h = lv_obj_get_height(o);
    lv_obj_set_style_transform_width(o, w * (v - 256) / 512, 0);
    lv_obj_set_style_transform_height(o, h * (v - 256) / 512, 0);
}
static void press_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, press_exec);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        lv_anim_set_values(&a, 256, 225);
        lv_anim_set_duration(&a, 70);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    } else {
        lv_anim_set_values(&a, 225, 256);
        lv_anim_set_duration(&a, 300);
        lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    }
    lv_anim_delete(o, press_exec);
    lv_anim_start(&a);
}
// a touch that became a page swipe or a sheet is never also a tap on what it started on
static bool s_swiped;
static void pressable(lv_obj_t *o, lv_event_cb_t cb, void *ud)
{
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, press_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(o, press_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(o, press_cb, LV_EVENT_PRESS_LOST, NULL);
    if (cb) lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, ud);
}

static lv_image_dsc_t dsc_for(uint16_t *px, int n)
{
    return (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = n, .h = n, .stride = n * 2 },
        .data_size = n * n * 2, .data = (const uint8_t *)px };
}

// ------------------------------------------------------------------ the panel
static lv_obj_t *s_panel, *s_strip, *s_page[PAGES], *s_dots[PAGES];
static int s_cur = PG_NOW;
static float s_off = -PAGE_W * PG_NOW;   // the strip's x, px

// Now playing
static lv_obj_t *s_bg, *s_chip, *s_chip_l, *s_art, *s_art_ph, *s_title, *s_sub;
static lv_obj_t *s_shuf, *s_play, *s_play_l, *s_next, *s_rep, *s_rep_dot, *s_rep_one;
static lv_obj_t *s_vol_track, *s_vol_fill, *s_note;
static struct { char id[16]; uint16_t *px; lv_image_dsc_t dsc; } s_artpic, s_bgpic, s_thumb[MAX_REC];
// Recent and Speakers
static lv_obj_t *s_rec_list, *s_rec_sub, *s_spk_list;
static lv_obj_t *s_rec_img[MAX_REC];
static char s_rec_img_id[MAX_REC][16];
static char s_rec_ids[MAX_REC][12];
static char s_room_names[MAX_ROOMS + 1][40];

static void dots_show(void)
{
    for (int i = 0; i < PAGES; i++)
        lv_obj_set_style_bg_color(s_dots[i], lv_color_hex(i == s_cur ? 0xFFFFFF : 0x5A5A5E), 0);
}

static void strip_apply(void *o, int32_t v)
{
    (void)o;
    s_off = v;
    lv_obj_set_style_translate_x(s_strip, v, 0);
}
static void strip_done(void *o) { (void)o; }
static void go_page(int page, float v)
{
    if (page < 0) page = 0;
    if (page >= PAGES) page = PAGES - 1;
    if (page != s_cur) ESP_LOGI(TAG, "page %s", page == PG_NOW ? "Now playing" : page == PG_RECENT ? "Recent" : "Speakers");
    s_cur = page;
    dots_show();
    gp_spring(&s_off, strip_apply, strip_done, s_off, -PAGE_W * page, v, 0.40f, 0.90f);
    if (page == PG_RECENT) post_job(J_RECENTS, NULL, NULL);
}

// ---- Now playing
static void chip_cb(lv_event_t *e) { (void)e; if (!s_swiped) go_page(PG_SPEAKERS, 0); }
static void play_cb(lv_event_t *e)
{
    if (s_swiped) return;
    (void)e;
    bool playing = !strcmp(s_d->now.state, "playing");
    snprintf(s_d->now.state, sizeof(s_d->now.state), "%s", playing ? "paused" : "playing");   // at once; the bridge confirms
    s_d->fresh_now = true;
    post_job(J_ACT, "toggle", NULL);
}
static void next_cb(lv_event_t *e) { (void)e; if (!s_swiped) post_job(J_ACT, "next", NULL); }
static void shuf_cb(lv_event_t *e)
{
    if (s_swiped) return;
    (void)e;
    s_d->now.shuffle = !s_d->now.shuffle;
    s_d->fresh_now = true;
    post_job(J_ACT, "shuffle", s_d->now.shuffle ? "1" : "0");
}
static void rep_cb(lv_event_t *e)   // off -> all -> one -> off
{
    if (s_swiped) return;
    (void)e;
    const char *r = s_d->now.repeat;
    const char *nx = !strcmp(r, "all") ? "one" : !strcmp(r, "one") ? "off" : "all";
    snprintf(s_d->now.repeat, sizeof(s_d->now.repeat), "%s", nx);
    s_d->fresh_now = true;
    post_job(J_ACT, "repeat", nx);
}

#define VOL_W 240
static void vol_show(int v)
{
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    lv_obj_set_width(s_vol_fill, 12 + (VOL_W - 12) * v / 100);
}
static void vol_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_area_t a;
    lv_obj_get_coords(s_vol_track, &a);
    int v = (p.x - a.x1) * 100 / VOL_W;
    v = v < 0 ? 0 : v > 100 ? 100 : v;
    if (c == LV_EVENT_PRESSED || c == LV_EVENT_PRESSING) {
        s_vol_held = true;
        s_d->now.volume = v;
        vol_show(v);
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        s_vol_held = false;
        char b[8];
        snprintf(b, sizeof(b), "%d", s_d->now.volume);
        post_job(J_ACT, "vol", b);
    }
}

static lv_obj_t *round_btn(lv_obj_t *par, int cx, int cy, int d, uint32_t bg, const char *sym, const lv_font_t *f,
                           uint32_t ink, lv_event_cb_t cb, lv_obj_t **lbl)
{
    lv_obj_t *b = box(par, d, d, LV_RADIUS_CIRCLE, bg);
    if (!bg) lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    at(b, cx, cy);
    lv_obj_set_ext_click_area(b, 10);
    lv_obj_t *l = label(b, f, ink, sym);
    lv_obj_center(l);
    pressable(b, cb, NULL);
    if (lbl) *lbl = l;
    return b;
}

static void build_now(lv_obj_t *pg)
{
    s_bg = lv_image_create(pg);   // the art, blurred and dimmed on the Mac, 3x: fills the round screen
    lv_obj_remove_flag(s_bg, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_antialias(s_bg, false);   // already soft: the plain 3x is cheaper to draw
    lv_obj_center(s_bg);
    hide(s_bg, true);

    // room chip: tap = Speakers
    s_chip = box(pg, LV_SIZE_CONTENT, 40, LV_RADIUS_CIRCLE, COL_CHIP);
    lv_obj_set_style_bg_opa(s_chip, 200, 0);
    lv_obj_set_style_pad_hor(s_chip, 16, 0);
    lv_obj_set_flex_flow(s_chip, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_chip, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_chip, 8, 0);
    label(s_chip, &lv_font_montserrat_16, 0xFFFFFF, LV_SYMBOL_VOLUME_MAX);
    s_chip_l = label(s_chip, &inter_semibold_17, 0xFFFFFF, "Speakers");
    lv_obj_align(s_chip, LV_ALIGN_TOP_MID, 0, 26);
    lv_obj_set_ext_click_area(s_chip, 8);
    pressable(s_chip, chip_cb, NULL);

    // album art, ~140 px, rounded
    s_art_ph = box(pg, ART_N, ART_N, 14, COL_ROW);   // until the picture comes
    at(s_art_ph, 233, 150);
    lv_obj_t *note = label(s_art_ph, &lv_font_montserrat_48, 0x5A5A5E, LV_SYMBOL_AUDIO);
    lv_obj_center(note);
    s_art = lv_image_create(pg);
    lv_obj_set_size(s_art, ART_N, ART_N);
    lv_obj_set_style_radius(s_art, 14, 0);
    lv_obj_set_style_clip_corner(s_art, true, 0);
    at(s_art, 233, 150);
    hide(s_art, true);

    s_title = label(pg, &inter_semibold_22, 0xFFFFFF, "");
    lv_obj_set_width(s_title, 330);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
    at(s_title, 233, 247);
    s_sub = label(pg, &inter_regular_17, 0xC7C7CC, "");
    lv_obj_set_width(s_sub, 330);
    lv_label_set_long_mode(s_sub, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_sub, LV_TEXT_ALIGN_CENTER, 0);
    at(s_sub, 233, 276);

    // shuffle, play/pause (big white circle), next, repeat
    s_shuf = round_btn(pg, 113, 335, 52, 0, LV_SYMBOL_SHUFFLE, &lv_font_montserrat_22, COL_GREY, shuf_cb, NULL);
    s_play = round_btn(pg, 203, 335, 72, 0xFFFFFF, LV_SYMBOL_PLAY, &lv_font_montserrat_28, 0x000000, play_cb, &s_play_l);
    s_next = round_btn(pg, 293, 335, 52, 0, LV_SYMBOL_NEXT, &lv_font_montserrat_28, 0xFFFFFF, next_cb, NULL);
    s_rep = round_btn(pg, 363, 335, 52, 0, LV_SYMBOL_LOOP, &lv_font_montserrat_22, COL_GREY, rep_cb, NULL);
    s_rep_dot = box(s_rep, 5, 5, LV_RADIUS_CIRCLE, 0xFFFFFF);   // on: white with a dot under it
    lv_obj_align(s_rep_dot, LV_ALIGN_BOTTOM_MID, 0, -2);
    s_rep_one = box(s_rep, 16, 16, LV_RADIUS_CIRCLE, 0xFFFFFF);   // repeat one: a small "1"
    lv_obj_align(s_rep_one, LV_ALIGN_TOP_RIGHT, -2, 4);
    lv_obj_t *one = label(s_rep_one, &inter_semibold_15, 0x000000, "1");
    lv_obj_center(one);
    lv_obj_set_style_pad_top(one, 0, 0);

    // volume
    lv_obj_t *lo = label(pg, &lv_font_montserrat_16, COL_GREY, LV_SYMBOL_VOLUME_MID);
    at(lo, 233 - VOL_W / 2 - 22, 400);
    lv_obj_t *hi = label(pg, &lv_font_montserrat_16, COL_GREY, LV_SYMBOL_VOLUME_MAX);
    at(hi, 233 + VOL_W / 2 + 24, 400);
    s_vol_track = box(pg, VOL_W, 10, LV_RADIUS_CIRCLE, COL_TRACK);
    at(s_vol_track, 233, 400);
    lv_obj_set_style_clip_corner(s_vol_track, true, 0);
    lv_obj_set_ext_click_area(s_vol_track, 18);
    lv_obj_add_flag(s_vol_track, LV_OBJ_FLAG_CLICKABLE);
    s_vol_fill = box(s_vol_track, 12, 10, LV_RADIUS_CIRCLE, 0xFFFFFF);
    lv_obj_align(s_vol_fill, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_event_cb(s_vol_track, vol_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_vol_track, vol_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_vol_track, vol_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_vol_track, vol_cb, LV_EVENT_PRESS_LOST, NULL);

    s_note = label(pg, &inter_regular_17, COL_GREY, "");   // "No Sonos speakers found", "Mac not reachable"
    lv_obj_set_width(s_note, 300);
    lv_obj_set_style_text_align(s_note, LV_TEXT_ALIGN_CENTER, 0);
    at(s_note, 233, 247);
    hide(s_note, true);
}

static void now_fill(void)
{
    const mnow_t *n = &s_d->now;
    bool none = !n->ok;
    hide(s_note, !none);
    hide(s_title, none);
    hide(s_sub, none);
    if (none) set_text(s_note, *n->error ? n->error : "Looking for your speakers...");
    set_text(s_chip_l, *n->room ? n->room : "Speakers");
    set_text(s_title, *n->title ? n->title : (*n->container ? n->container : "Not playing"));
    char sub[140];
    if (*n->artist && *n->container) snprintf(sub, sizeof(sub), "%s - %s", n->artist, n->container);
    else snprintf(sub, sizeof(sub), "%s", *n->artist ? n->artist : n->container);
    set_text(s_sub, sub);
    set_text(s_play_l, !strcmp(n->state, "playing") ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    lv_obj_set_style_text_color(lv_obj_get_child(s_shuf, 0), lv_color_hex(n->shuffle ? 0xFFFFFF : COL_GREY), 0);
    bool rep = !strcmp(n->repeat, "all") || !strcmp(n->repeat, "one");
    lv_obj_set_style_text_color(lv_obj_get_child(s_rep, 0), lv_color_hex(rep ? 0xFFFFFF : COL_GREY), 0);
    hide(s_rep_dot, !rep);
    hide(s_rep_one, strcmp(n->repeat, "one") != 0);
    if (!s_vol_held) vol_show(n->volume);
}

// ---- lists (Recent, Speakers): a page-high column that scrolls when it's long;
// rows run wide and the round glass may clip them (owner likes that)
static lv_obj_t *list_page(lv_obj_t *pg, const char *title, lv_obj_t **sub)
{
    lv_obj_t *l = lv_obj_create(pg);
    lv_obj_remove_style_all(l);
    lv_obj_set_size(l, PAGE_W, 466);
    lv_obj_add_flag(l, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_SCROLL_ELASTIC);   // at an end the swipe is the drawer's or the chat's
    lv_obj_set_scroll_dir(l, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(l, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(l, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(l, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(l, 34, 0);
    lv_obj_set_style_pad_bottom(l, 70, 0);
    lv_obj_set_style_pad_row(l, 8, 0);
    label(l, &inter_bold_28, 0xFFFFFF, title);
    lv_obj_t *s = label(l, &inter_regular_17, COL_GREY, "");
    lv_obj_set_style_pad_bottom(s, 6, 0);
    if (sub) *sub = s;
    return l;
}

static lv_obj_t *list_row(lv_obj_t *list, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *r = box(list, 420, 80, 18, COL_ROW);
    lv_obj_set_style_pad_hor(r, 12, 0);
    pressable(r, cb, ud);
    return r;
}

static void equalizer(lv_obj_t *r)   // the one playing now
{
    static const int h[] = { 10, 18, 13 };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = box(r, 4, h[i], 1, 0xFFFFFF);
        lv_obj_align(b, LV_ALIGN_RIGHT_MID, -8 - (2 - i) * 7, 9 - h[i] / 2);
    }
}

static void rec_cb(lv_event_t *e)
{
    if (s_swiped) return;
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    ESP_LOGI(TAG, "play recent %s", s_rec_ids[i]);
    post_job(J_PLAY, NULL, s_rec_ids[i]);
    go_page(PG_NOW, 0);   // back to Now playing as it starts
}

static void thumb_set(lv_obj_t *img, const char *id)
{
    for (int k = 0; k < MAX_REC; k++)
        if (s_thumb[k].px && *id && !strcmp(s_thumb[k].id, id)) {
            lv_image_set_src(img, &s_thumb[k].dsc);
            return;
        }
}

static void rec_fill(void)
{
    // rows after the title and the "Tap to play in" line
    while (lv_obj_get_child_count(s_rec_list) > 2) lv_obj_delete(lv_obj_get_child(s_rec_list, 2));
    char sub[80];
    snprintf(sub, sizeof(sub), *s_d->rec_room ? "Tap to play in %s" : "Tap to play", s_d->rec_room);
    set_text(s_rec_sub, sub);
    for (int i = 0; i < MAX_REC; i++) { s_rec_img[i] = NULL; s_rec_img_id[i][0] = 0; }
    if (!s_d->nrec) {
        lv_obj_t *l = label(s_rec_list, &inter_regular_17, COL_GREY, "Play something on Sonos and it shows up here.");
        lv_obj_set_width(l, 300);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    for (int i = 0; i < s_d->nrec; i++) {
        const mrec_t *m = &s_d->rec[i];
        snprintf(s_rec_ids[i], sizeof(s_rec_ids[i]), "%s", m->id);
        lv_obj_t *r = list_row(s_rec_list, rec_cb, (void *)(intptr_t)i);
        lv_obj_t *ph = box(r, THUMB_N, THUMB_N, 10, 0x3A3A3C);
        lv_obj_align(ph, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t *n = label(ph, &lv_font_montserrat_20, 0x6A6A6E, LV_SYMBOL_AUDIO);
        lv_obj_center(n);
        lv_obj_t *img = lv_image_create(r);
        lv_obj_set_size(img, THUMB_N, THUMB_N);
        lv_obj_set_style_radius(img, 10, 0);
        lv_obj_set_style_clip_corner(img, true, 0);
        lv_obj_align(img, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
        s_rec_img[i] = img;
        snprintf(s_rec_img_id[i], sizeof(s_rec_img_id[i]), "%s", m->art);
        thumb_set(img, m->art);
        lv_obj_t *t = label(r, &inter_semibold_20, 0xFFFFFF, m->title);
        lv_obj_set_width(t, 230);
        lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
        lv_obj_align(t, LV_ALIGN_TOP_LEFT, THUMB_N + 14, 10);
        char line[48];
        snprintf(line, sizeof(line), "%s - %s", !strcmp(m->kind, "album") ? "Album" : !strcmp(m->kind, "station") ? "Station" : "Playlist", m->ago);
        lv_obj_t *s = label(r, &inter_regular_15, COL_GREY, line);
        lv_obj_align(s, LV_ALIGN_TOP_LEFT, THUMB_N + 14, 38);
        bool apple = !strcmp(m->service, "apple"), spot = !strcmp(m->service, "spotify");
        if (apple || spot) {   // the service as a small coloured tag
            lv_obj_t *tag = box(r, LV_SIZE_CONTENT, 20, LV_RADIUS_CIRCLE, apple ? COL_APPLE : COL_SPOTIFY);
            lv_obj_set_style_pad_hor(tag, 8, 0);
            lv_obj_t *tl = label(tag, &inter_semibold_15, 0xFFFFFF, apple ? "Apple Music" : "Spotify");
            lv_obj_center(tl);
            lv_obj_align(tag, LV_ALIGN_TOP_LEFT, THUMB_N + 14 + lv_obj_get_width(s) + 8, 37);
            lv_obj_update_layout(s);
            lv_obj_align(tag, LV_ALIGN_TOP_LEFT, THUMB_N + 14 + lv_obj_get_width(s) + 8, 37);
        }
        if (m->playing) equalizer(r);
    }
}

static void room_cb(lv_event_t *e)
{
    if (s_swiped) return;
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    bool every = i == MAX_ROOMS;
    ESP_LOGI(TAG, "room %s", every ? "Everywhere" : s_room_names[i]);
    // the check moves at once; the bridge confirms
    for (int k = 0; k < s_d->nr; k++) s_d->rooms[k].selected = !every && k == i;
    if (!every) snprintf(s_d->now.room, sizeof(s_d->now.room), "%s", s_room_names[i]);
    s_d->fresh_now = true;
    post_job(J_ROOM, every ? "everywhere" : "", every ? "" : s_room_names[i]);
    go_page(PG_NOW, 0);
}

static void check(lv_obj_t *r)
{
    lv_obj_t *c = label(r, &lv_font_montserrat_22, COL_GREEN, LV_SYMBOL_OK);
    lv_obj_align(c, LV_ALIGN_RIGHT_MID, -10, 0);
}

static void spk_fill(void)
{
    while (lv_obj_get_child_count(s_spk_list) > 2) lv_obj_delete(lv_obj_get_child(s_spk_list, 2));
    for (int i = 0; i < s_d->nr; i++) {
        const mroom_t *m = &s_d->rooms[i];
        snprintf(s_room_names[i], sizeof(s_room_names[i]), "%s", m->name);
        lv_obj_t *r = list_row(s_spk_list, room_cb, (void *)(intptr_t)i);
        lv_obj_t *dot = box(r, 10, 10, LV_RADIUS_CIRCLE, m->playing ? COL_GREEN : 0x48484A);
        lv_obj_align(dot, LV_ALIGN_LEFT_MID, 8, 0);
        lv_obj_t *t = label(r, &inter_semibold_22, 0xFFFFFF, m->name);
        lv_obj_align(t, LV_ALIGN_TOP_LEFT, 30, 12);
        char line[96];
        if (*m->with) snprintf(line, sizeof(line), "With %s", m->with);
        else snprintf(line, sizeof(line), "%s", m->line);
        lv_obj_t *s = label(r, &inter_regular_15, COL_GREY, line);
        lv_obj_set_width(s, 300);
        lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
        lv_obj_align(s, LV_ALIGN_TOP_LEFT, 30, 44);
        if (m->selected && !s_d->everywhere) check(r);
    }
    if (s_d->nr > 1) {   // every speaker in one group
        lv_obj_t *r = list_row(s_spk_list, room_cb, (void *)(intptr_t)MAX_ROOMS);
        lv_obj_t *t = label(r, &inter_semibold_22, 0xFFFFFF, "Everywhere");
        lv_obj_align(t, LV_ALIGN_LEFT_MID, 30, 0);
        if (s_d->everywhere) check(r);
    }
    if (!s_d->nr) {
        lv_obj_t *l = label(s_spk_list, &inter_regular_17, COL_GREY, "No Sonos speakers found yet.");
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
}

// ------------------------------------------------- the finger: pages sideways, sheets up/down
// Like the chat sheet and the drawer (nav.c): the strip follows the finger 1:1,
// a little rubber band past the ends, and on release the flick is projected
// (gp_project) and a spring with the finger's speed settles on the nearest page
// (at most one page per swipe): past halfway, or a quick flick, turns the page.
// Up and down go to nav: the drawer comes up over Music, the chat comes down.
// Polled (like watch.c), so buttons and lists underneath keep their own touches.
enum { D_NONE, D_WAIT, D_PAGE, D_SHEET, D_IGNORE };
static lv_timer_t *s_drag_timer;
static void drag_tick(lv_timer_t *t)
{
    (void)t;
    static int mode = D_NONE, start_page;
    static lv_point_t p0;
    static float off0;
    static gp_tracker_t tx, ty;
    lv_indev_t *in = lv_indev_get_next(NULL);
    while (in && lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) in = lv_indev_get_next(in);
    if (!in || !s_panel || lv_obj_has_flag(s_panel, LV_OBJ_FLAG_HIDDEN)) { mode = D_NONE; return; }
    lv_point_t p;
    lv_indev_get_point(in, &p);
    bool pressed = lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED;
    uint32_t now = lv_tick_get();
    if (pressed && mode == D_NONE) {
        mode = D_WAIT;
        s_swiped = false;
        p0 = p;
        off0 = s_off;
        start_page = s_cur;
        gp_track_reset(&tx);
        gp_track_reset(&ty);
        gp_track(&tx, now, p.x);
        gp_track(&ty, now, p.y);
        return;
    }
    if (pressed) {
        gp_track(&tx, now, p.x);
        gp_track(&ty, now, p.y);
        int dx = p.x - p0.x, dy = p.y - p0.y;
        if (mode == D_WAIT) {
            if (LV_ABS(dx) < 10 && LV_ABS(dy) < 10) return;   // still a tap
            if (s_vol_held) { mode = D_IGNORE; return; }       // the volume slider has it
            if (LV_ABS(dx) > LV_ABS(dy)) {
                mode = D_PAGE;
                gp_spring_stop(&s_off);
                off0 = s_off;
            } else {
                // a list scrolled away from that end scrolls first
                lv_obj_t *list = s_cur == PG_RECENT ? s_rec_list : s_cur == PG_SPEAKERS ? s_spk_list : NULL;
                if (list && ((dy > 0 && lv_obj_get_scroll_y(list) > 0) || (dy < 0 && lv_obj_get_scroll_bottom(list) > 0))) {
                    mode = D_IGNORE;
                    return;
                }
                mode = D_SHEET;
                nav_music_sheet(0, dy, 0);
            }
            s_swiped = true;
            lv_indev_reset(in, NULL);       // the button under the finger gets PRESS_LOST, not a click
            lv_indev_wait_release(in);
            p0 = p;                         // from here, 1:1 with the finger
            if (mode == D_PAGE) dx = 0;
            dy = 0;
        }
        if (mode == D_PAGE) {
            float x = off0 + dx, lo = -PAGE_W * (PAGES - 1);
            if (x > 0) x = gp_rubber(x, PAGE_W);
            else if (x < lo) x = lo - gp_rubber(lo - x, PAGE_W);
            strip_apply(NULL, (int32_t)x);
        } else if (mode == D_SHEET) {
            nav_music_sheet(1, p.y - p0.y, 0);
        }
        return;
    }
    // released
    if (mode == D_PAGE) {
        float v = gp_velocity(&tx);
        float rest = gp_project(s_off, v);
        int page = (int)((-rest + PAGE_W / 2) / PAGE_W);
        if (rest > 0) page = 0;
        if (page > start_page + 1) page = start_page + 1;
        if (page < start_page - 1) page = start_page - 1;
        go_page(page, v);
    } else if (mode == D_SHEET) {
        nav_music_sheet(2, p.y - p0.y, gp_velocity(&ty));
    }
    mode = D_NONE;
}

// ------------------------------------------------------------------ pictures in
static void pic_free(uint16_t **px, lv_image_dsc_t *d)
{
    if (!*px) return;
    lv_image_cache_drop(d);
    heap_caps_free(*px);
    *px = NULL;
}

// a music card's thumbnail in the chat: each card owns a copy, freed with it
typedef struct { char id[16]; uint16_t *px; lv_image_dsc_t dsc; } cardpic_t;
static lv_obj_t *s_card_img[4];
static void card_img_deleted(lv_event_t *e)
{
    lv_obj_t *img = lv_event_get_target(e);
    cardpic_t *cp = lv_event_get_user_data(e);
    for (int i = 0; i < 4; i++) if (s_card_img[i] == img) s_card_img[i] = NULL;
    if (cp) { if (cp->px) { lv_image_cache_drop(&cp->dsc); heap_caps_free(cp->px); } heap_caps_free(cp); }
}

static void take_pics(void)   // display lock held
{
    for (int i = 0; i < INBOX; i++) {
        mpic_t p;
        xSemaphoreTake(s_mu, portMAX_DELAY);
        p = s_inbox[i];
        s_inbox[i].px = NULL;
        xSemaphoreGive(s_mu);
        if (!p.px) continue;
        if (p.card) {
            bool used = false;
            for (int k = 0; k < 4; k++) {
                lv_obj_t *img = s_card_img[k];
                if (!img) continue;
                cardpic_t *cp = lv_obj_get_user_data(img);
                if (!cp || cp->px || strcmp(cp->id, p.id)) continue;
                cp->px = heap_caps_malloc(THUMB_N * THUMB_N * 2, MALLOC_CAP_SPIRAM);
                if (!cp->px) continue;
                memcpy(cp->px, p.px, THUMB_N * THUMB_N * 2);
                cp->dsc = dsc_for(cp->px, THUMB_N);
                lv_image_set_src(img, &cp->dsc);
                used = true;
            }
            (void)used;
            heap_caps_free(p.px);
            continue;
        }
        if (!s_panel || !s_open) { heap_caps_free(p.px); continue; }   // closed meanwhile
        if (p.n == ART_N) {
            lv_image_set_src(s_art, NULL);
            pic_free(&s_artpic.px, &s_artpic.dsc);
            s_artpic.px = p.px;
            snprintf(s_artpic.id, sizeof(s_artpic.id), "%s", p.id);
            s_artpic.dsc = dsc_for(p.px, ART_N);
            lv_image_set_src(s_art, &s_artpic.dsc);
            hide(s_art, false);
        } else if (p.n == BG_N) {
            lv_image_set_src(s_bg, NULL);
            pic_free(&s_bgpic.px, &s_bgpic.dsc);
            s_bgpic.px = p.px;
            s_bgpic.dsc = dsc_for(p.px, BG_N);
            lv_image_set_src(s_bg, &s_bgpic.dsc);
            lv_image_set_scale(s_bg, 256 * 3);
            lv_obj_center(s_bg);
            hide(s_bg, false);
        } else {   // a Recent thumbnail: into a free (or the oldest) slot
            int k = 0;
            for (int m = 0; m < MAX_REC; m++) if (!s_thumb[m].px) { k = m; break; }
            for (int r = 0; r < MAX_REC; r++)   // a row still showing the slot's old picture lets it go
                if (s_rec_img[r] && s_thumb[k].px && lv_image_get_src(s_rec_img[r]) == &s_thumb[k].dsc)
                    lv_image_set_src(s_rec_img[r], NULL);
            pic_free(&s_thumb[k].px, &s_thumb[k].dsc);
            s_thumb[k].px = p.px;
            snprintf(s_thumb[k].id, sizeof(s_thumb[k].id), "%s", p.id);
            s_thumb[k].dsc = dsc_for(p.px, THUMB_N);
            for (int r = 0; r < MAX_REC; r++)
                if (s_rec_img[r] && !strcmp(s_rec_img_id[r], p.id)) lv_image_set_src(s_rec_img[r], &s_thumb[k].dsc);
        }
    }
}

// ------------------------------------------------------------------ public
void music_build(lv_obj_t *panel)
{
    s_panel = panel;
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x000000), 0);
    s_strip = lv_obj_create(panel);
    lv_obj_remove_style_all(s_strip);
    lv_obj_set_size(s_strip, PAGE_W * PAGES, 466);
    lv_obj_set_pos(s_strip, 0, 0);
    lv_obj_remove_flag(s_strip, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < PAGES; i++) {
        s_page[i] = lv_obj_create(s_strip);
        lv_obj_remove_style_all(s_page[i]);
        lv_obj_set_size(s_page[i], PAGE_W, 466);
        lv_obj_set_pos(s_page[i], PAGE_W * i, 0);
        lv_obj_remove_flag(s_page[i], LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    }
    s_spk_list = list_page(s_page[PG_SPEAKERS], "Speakers", NULL);
    build_now(s_page[PG_NOW]);
    s_rec_list = list_page(s_page[PG_RECENT], "Recent", &s_rec_sub);
    // page dots at the bottom
    lv_obj_t *dots = lv_obj_create(panel);
    lv_obj_remove_style_all(dots);
    lv_obj_set_size(dots, LV_SIZE_CONTENT, 10);
    lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(dots, 10, 0);
    lv_obj_remove_flag(dots, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    for (int i = 0; i < PAGES; i++) s_dots[i] = box(dots, 8, 8, LV_RADIUS_CIRCLE, 0x5A5A5E);
    lv_obj_align(dots, LV_ALIGN_BOTTOM_MID, 0, -26);
    s_cur = PG_NOW;
    strip_apply(NULL, -PAGE_W * PG_NOW);
    dots_show();
    now_fill();
    spk_fill();
}

void music_shown(void)
{
    gp_spring_stop(&s_off);
    s_cur = PG_NOW;   // it always opens on Now playing
    strip_apply(NULL, -PAGE_W * PG_NOW);
    dots_show();
    lv_obj_scroll_to_y(s_rec_list, 0, LV_ANIM_OFF);
    lv_obj_scroll_to_y(s_spk_list, 0, LV_ANIM_OFF);
    s_open = true;
    s_have_art[0] = s_have_bg[0] = 0;   // pictures were freed when it closed
    for (int i = 0; i < WANT_THUMBS; i++) s_have_thumb[i][0] = 0;
    if (!s_drag_timer) s_drag_timer = lv_timer_create(drag_tick, 15, NULL);
    post_job(J_STATE, NULL, NULL);
    post_job(J_RECENTS, NULL, NULL);
    ESP_LOGI(TAG, "opened: Now playing");
}

void music_hidden(void)
{
    if (!s_open) return;
    s_open = false;
    s_vol_held = false;
    if (s_drag_timer) { lv_timer_delete(s_drag_timer); s_drag_timer = NULL; }
    // ~240 KB of pictures back to PSRAM (Pals and the chat's backdrop need it)
    lv_image_set_src(s_art, NULL);
    hide(s_art, true);
    pic_free(&s_artpic.px, &s_artpic.dsc);
    lv_image_set_src(s_bg, NULL);
    hide(s_bg, true);
    pic_free(&s_bgpic.px, &s_bgpic.dsc);
    for (int r = 0; r < MAX_REC; r++) if (s_rec_img[r]) lv_image_set_src(s_rec_img[r], NULL);
    for (int k = 0; k < MAX_REC; k++) pic_free(&s_thumb[k].px, &s_thumb[k].dsc);
    ESP_LOGI(TAG, "closed: pictures freed");
}

void music_tick(void)
{
    if (!s_d) return;
    if (s_want_open) {
        s_want_open = false;
        if (nav_on_home() && !talk_busy()) nav_open_music();
    }
    bsp_display_lock(-1);
    take_pics();
    if (s_panel && s_open) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        bool fn = s_d->fresh_now, fr = s_d->fresh_rec;
        s_d->fresh_now = s_d->fresh_rec = false;
        xSemaphoreGive(s_mu);
        if (fn) {
            now_fill();
            if (s_cur != PG_SPEAKERS || !lv_obj_get_scroll_y(s_spk_list)) spk_fill();
            if (!*s_d->now.art) { hide(s_art, true); hide(s_bg, true); }
        }
        if (fr && !(s_cur == PG_RECENT && lv_obj_get_scroll_y(s_rec_list) > 0)) rec_fill();
        else if (fr) s_d->fresh_rec = true;   // not while you're scrolled into it
    }
    bsp_display_unlock();
}

void music_on_wake(void)
{
    post_job(J_WAKE, NULL, NULL);
}

// ------------------------------------------------------------------ the chat's card
bool music_card_json(const char *json) { return json && strstr(json, "\"music\"") != NULL; }

static void card_cb(lv_event_t *e) { (void)e; nav_open_music(); }

lv_obj_t *music_card_create(lv_obj_t *parent, const char *json)
{
    cJSON *j = cJSON_Parse(json);
    if (!j || !JS(j, "music")) { cJSON_Delete(j); return NULL; }
    lv_obj_t *c = box(parent, 380, 88, 22, COL_ROW);
    lv_obj_set_style_pad_hor(c, 12, 0);
    lv_obj_align(c, LV_ALIGN_LEFT_MID, 0, 0);
    pressable(c, card_cb, NULL);
    lv_obj_t *ph = box(c, THUMB_N, THUMB_N, 10, 0x3A3A3C);
    lv_obj_align(ph, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *n = label(ph, &lv_font_montserrat_20, 0x8E8E93, LV_SYMBOL_AUDIO);
    lv_obj_center(n);
    const char *art = cJSON_IsString(JS(j, "art")) ? JS(j, "art")->valuestring : "";
    if (*art) {
        lv_obj_t *img = lv_image_create(c);
        lv_obj_set_size(img, THUMB_N, THUMB_N);
        lv_obj_set_style_radius(img, 10, 0);
        lv_obj_set_style_clip_corner(img, true, 0);
        lv_obj_align(img, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
        cardpic_t *cp = heap_caps_calloc(1, sizeof(*cp), MALLOC_CAP_SPIRAM);
        if (cp) {
            snprintf(cp->id, sizeof(cp->id), "%s", art);
            lv_obj_set_user_data(img, cp);
            lv_obj_add_event_cb(img, card_img_deleted, LV_EVENT_DELETE, cp);
            int slot = 0;
            for (int i = 0; i < 4; i++) if (!s_card_img[i]) { slot = i; break; }
            s_card_img[slot] = img;   // the oldest card just keeps its note glyph
            post_job(J_CARD, NULL, art);
        }
    }
    const char *title = cJSON_IsString(JS(j, "title")) ? JS(j, "title")->valuestring : "Music";
    const char *room = cJSON_IsString(JS(j, "room")) ? JS(j, "room")->valuestring : "";
    lv_obj_t *t = label(c, &inter_semibold_20, 0xFFFFFF, title);
    lv_obj_set_width(t, 270);
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, THUMB_N + 14, 14);
    lv_obj_t *s = label(c, &inter_regular_17, COL_GREY, *room ? room : "Sonos");
    lv_obj_align(s, LV_ALIGN_TOP_LEFT, THUMB_N + 14, 46);
    cJSON_Delete(j);
    return c;
}

void music_init(void)
{
#if CONFIG_PUFFS_MILESTONE >= 5
    if (s_q) return;
    s_d = heap_caps_calloc(1, sizeof(*s_d), MALLOC_CAP_SPIRAM);
    s_mu = xSemaphoreCreateMutex();
    s_q = xQueueCreate(8, sizeof(job_t));
    if (!s_d || !s_mu || !s_q) { ESP_LOGE(TAG, "no memory: Music is off"); s_d = NULL; return; }
    snprintf(s_d->now.state, sizeof(s_d->now.state), "stopped");
    snprintf(s_d->now.repeat, sizeof(s_d->now.repeat), "off");
    xTaskCreatePinnedToCoreWithCaps(worker, "music", 8192, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM);
#endif
}
