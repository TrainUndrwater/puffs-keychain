// music.c: the Music app (Sonos, through the Mac bridge). See music.h.
// Approved mockups: firmware/mockups/sonos-music-v2.png (owner, 11 Dec 7:36), the four-page
// layout in sonos-music-v4.png (owner, 11 Dec 8:08).
#include "music.h"
#include "montserrat_cut.h"
#include "ui_drain.h"   // what's under it, drawn first: at most 1 s (27 Dec freezes)
#include "ui_micro.h"
#include "audio.h"
#include "haptic_lab_logic.h"
#include "ui_press.h"
#include "ui_card.h"
#include "ui_drag.h"
#include "ui_pager.h"
#include "ui_carousel.h"
#include "ui_meas.h"   // the tear meter's lines (27 Dec)
#include "music_logic.h"
#include "psram_top.h"   // the playing cover's block, from PSRAM's top (27 Dec)
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>   // the ring's near-miss log: r
#include <sys/stat.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/idf_additions.h"
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "use_log.h"
#include "mem_note.h"
// the swipe bench's lines: on the serial log and in battery.log (the Mac reads that one; no USB serial)
#define BENCH_LOG(...) do { ESP_LOGI(TAG, __VA_ARGS__); use_log(__VA_ARGS__); } while (0)
#include "esp_timer.h"
#include "esp_log.h"
#include "cJSON.h"
#include "bsp/esp-bsp.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "src/core/lv_obj_event_private.h"   // lv_hit_test_info_t: the volume ring never takes a touch
#include "src/core/lv_obj_private.h"          // the ring's cached picture is mixed straight into the strip
#include "src/draw/sw/lv_draw_sw_mask_private.h"   // the ring's arcs measured once, as LVGL measures them
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include "gesture_physics.h"
#include "nav.h"
#include "ui_status.h"
#include "sync.h"
#include "talk.h"
#include "app.h"
#include "pwrsleep.h"
#include "live.h"
#include "sonos_direct.h"
#include "sonos_find.h"
#include "sonos_find_logic.h"
#include "camplay.h"
#include "sonos_parse.h"
#include "storage.h"
#include "ui_backdrop.h"
#include "ui_cache.h"
#include "sdkconfig.h"
#include "haptic.h"
#include "bigbuf.h"
#include "cam_alert.h"
#include "hw_volume_logic.h"
#include "hw_volume.h"   // nav_music_on_top
#include "ui_fps.h"     // a real finger stops the bench
#include <stdatomic.h>
#include <stdint.h>
#include "nvs.h"
#include "esp_jpeg_dec.h"

static const char *TAG = "music";

LV_FONT_DECLARE(inter_bold_28);
LV_FONT_DECLARE(inter_semibold_150_vol);   // the volume screen's number (tools/make_volume_font.py)
LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_semibold_24);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_semibold_17);
LV_FONT_DECLARE(inter_regular_26);
LV_FONT_DECLARE(inter_regular_22);
LV_FONT_DECLARE(inter_semibold_15);
LV_FONT_DECLARE(inter_regular_21);
LV_FONT_DECLARE(inter_regular_15);
LV_FONT_DECLARE(inter_semibold_62_clock);   // the ring's big number (digits only)

#define COL_GREY    0x8E8E93
#define COL_ROW     0x1C1C1E
#define COL_CHIP    0x2C2C2E
#define COL_TRACK   0x48484A
#define COL_SUBTEXT 0xECECEC   // artist · album on Now playing (owner, 11 Dec 12:28)
#define SHADOW_OPA  90         // ~35%: the text's faint shadow
#define TRACK_OPA   95         // ~37% white: a slider's empty part
#define COL_GREEN   0x30D158   // the selected room's check (every yes is green)
#define COL_APPLE   0xFA2D48   // Apple Music's pink
#define COL_SPOTIFY 0x1DB954   // Spotify's green
#define COL_SPOTIFY_DOT 0x1ED760   // the chat card's service dot (16 Dec)
#define PAGE_W      466
#define PAGES       3   // Now playing, Controls, Recent (20 Dec: no Home page, a pull down goes home; 27 Dec: Speakers
                         // became the room chip's sheet)
// swipe left: on to the next. Home is to the left of Now playing (owner, 16 Dec: a quicker way
// home than swiping up); Music still opens on Now playing.
enum { PG_NOW = 0, PG_CTRL = 1, PG_RECENT = 2 };
#define ART_N   140            // Now playing (iOS redesign, proposed-17: 220 -> 176, room for the transport)
#define THUMB_N 92             // a Recent card's cover: 8 px in from the card's edge, top and bottom (owner, 13 Dec)
#define THUMB_INSET 14         // from the card's left edge (owner: not against the edge)
#define THUMB_GAP 16           // between the cover and the text
#define THUMB_R 18             // its own corners, nesting inside the card's 26
#define THUMB_SLOTS 8          // covers held at once: the cards on screen and around them (8 x 12.8 KB)
#define CARD_N  92             // the chat's music card's cover (the 92 px art, 16 Dec)
#define MAX_ROOMS 10
#define MAX_REC   16
#define MAX_MEMBERS 8

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// ------------------------------------------------------------------ data (worker <-> UI, under s_mu)
typedef struct { char name[40], line[64], with[40]; bool playing, selected; } mroom_t;
typedef struct { char id[12], title[64], kind[10], service[10], art[16], ago[16], room[32]; bool playing; } mrec_t;
typedef struct {
    bool ok, shuffle;
    char room[40], title[80], artist[64], container[64], art[SP_ART_URL], state[10], repeat[4], error[64], transport[16], scheme[24];   // art: an id, or the speaker's link
    int volume, pos, dur;   // pos, dur: the song's place and length, s (the Mac's; 0 when unknown)
    struct { char name[40]; int volume; } mem[MAX_MEMBERS];   // the speakers playing together
    int nmem;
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
    bool rec_never;                 // no Recent list yet, from the Mac or the card: "Needs your Mac"
} mdata_t;
static mdata_t *s_d;             // PSRAM
static SemaphoreHandle_t s_mu;
static volatile bool s_open;      // the panel is up: poll now-playing, fetch pictures
static volatile bool s_want_open; // a wake found music playing: open it (music_tick)
static volatile bool s_home_idle; // on home (the pal), screen awake: the worker checks for music now and then
static bool s_as_home;            // Music is up as home (music_is_home)
static music_snooze_t s_snz;        // you left Music yourself: not home till new music (12 Dec 9:47 PM)
static bool home_wanted(void);
static bool home_open_wanted(void);
static void snooze_what(char *w, size_t n);
static bool playing_now(void);
static int64_t s_paused_since = -1;   // when the chosen group paused (-1: playing or stopped)
static int s_vol_cap;   // the controlled group's limit ("volume_max": its loudest-allowed speaker's); 0: SONOS_VOL_MAX
#define VOL_CAP sp_vol_cap(s_vol_cap)
// The rooms' own limits (sonos_parse.h): from the Mac's "volume_limits", kept in NVS for when the Mac is off
#define CAPS_NVS_KEY "sonos_caps"
static char s_caps_line[SP_CAPS_N * 48];
static ui_detent_t s_vdet;   // the volume drag's 1 % clicks
static volatile bool s_vol_held;  // the volume slider is under a finger: no refresh under it
static volatile bool vp_open_flag; // the Volume panel is up: ask each speaker's own volume too

// pictures fetched by the worker, handed to the UI (music_tick) through these slots
enum { PIC_BRIDGE, PIC_CARD, PIC_KEPT };   // where a cover came from ("music cover: ... source")
typedef struct { char id[16]; uint32_t key; int n; uint16_t *px; bool card; uint8_t src; } mpic_t;
#define INBOX 6
static mpic_t s_inbox[INBOX];

// The last few tracks' art and backdrops, kept when they're replaced or Music closes, so going
// back to them is instant and asks the Mac for nothing (owner, 11 Dec 11:16: the art was gone and
// fetched again every time). Only while PSRAM has room: below PC_FLOOR they're freed as before.
#define PC_KEEP  1                 // covers kept: 3 each held ~430 KB and cut the largest block 376 -> 232 KB (11 Dec 12:51)
#define PC_CAP   PC_KEEP
#define PC_FLOOR (320 * 1024)      // the largest free PSRAM block kept for Pals and the chat
static struct { int n; uint32_t key; uint16_t *px; int64_t used; } s_pc[PC_CAP];   // under s_mu
static int s_pc_kind[PC_CAP];
static int64_t s_pc_used[PC_CAP];

static void pc_put(uint32_t key, int n, uint16_t *px)   // takes px (not under s_mu)
{
    if (!px) return;
    uint16_t *drop = NULL;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (int i = 0; i < PC_CAP; i++) if (s_pc_kind[i] == n && s_pc[i].key == key) { drop = px; px = NULL; break; }
    if (px && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < PC_FLOOR) { drop = px; px = NULL; }
    if (px) {
        int k = music_pc_slot(s_pc_kind, s_pc_used, PC_CAP, n, PC_KEEP);
        if (k < 0) drop = px;
        else {
            drop = s_pc[k].px;   // the oldest of its kind goes
            s_pc[k].n = s_pc_kind[k] = n;
            s_pc[k].key = key;
            s_pc[k].px = px;
            s_pc[k].used = s_pc_used[k] = esp_timer_get_time();
        }
    }
    xSemaphoreGive(s_mu);
    if (drop) heap_caps_free(drop);
}

static void pc_only(uint32_t key)   // Music closing: just the playing track's pictures stay kept
{
    uint16_t *drop[PC_CAP] = { 0 };
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (int i = 0; i < PC_CAP; i++)
        if (s_pc_kind[i] && s_pc[i].key != key) { drop[i] = s_pc[i].px; s_pc[i].px = NULL; s_pc[i].n = s_pc_kind[i] = 0; }
    xSemaphoreGive(s_mu);
    for (int i = 0; i < PC_CAP; i++) if (drop[i]) heap_caps_free(drop[i]);
}

static uint16_t *pc_take(uint32_t key, int n)   // the kept picture, now the caller's; or NULL
{
    uint16_t *px = NULL;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (int i = 0; i < PC_CAP; i++)
        if (s_pc_kind[i] == n && s_pc[i].key == key) {
            px = s_pc[i].px;
            s_pc[i].px = NULL;
            s_pc[i].n = s_pc_kind[i] = 0;
            break;
        }
    xSemaphoreGive(s_mu);
    return px;
}

static bool inbox_put(const char *id, uint32_t key, int n, uint16_t *px, bool card, uint8_t src)   // to the UI
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int slot = -1;
    for (int i = 0; i < INBOX; i++) if (!s_inbox[i].px) { slot = i; break; }
    if (slot >= 0) {
        s_inbox[slot] = (mpic_t){ .key = key, .n = n, .px = px, .card = card, .src = src };
        snprintf(s_inbox[slot].id, sizeof(s_inbox[slot].id), "%s", id);
    }
    xSemaphoreGive(s_mu);
    return slot >= 0;
}

// ------------------------------------------------------------------ http (as watch.c)
static esp_http_client_handle_t client(const char *path, esp_http_client_method_t m, int timeout,
                                       bool body, sync_seal_t **seal)
{
    // a picture link can be ~1000 characters encoded: 220 cut off its "&s=176", so the bridge sent
    // 140 px and the link half (16 Dec 6:37 PM, Now playing blank). Worker task only: PSRAM, static.
    static char url[1400];
    int w = snprintf(url, sizeof(url), "%s%s", sync_bridge_url(), path);
    if (w >= (int)sizeof(url)) { ESP_LOGW(TAG, "a request too long for its buffer (%d): not sent", w); return NULL; }
    esp_http_client_config_t cfg = { .url = url, .method = m, .timeout_ms = timeout, .buffer_size = 2048,
                                     .buffer_size_tx = w > 400 ? 1536 : 0 };   // a long picture link: the request line must fit (0: the usual 512)
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    sync_http_auth(c, m, url, body, seal);
    return c;
}

// The Mac asleep (owner, 19 Dec 7:56 AM: a Recent tap played straight to Sonos, but slowly): each
// art or list request waited out its whole timeout, and a tap's play job queued behind them. After
// one request that gets no answer at all, the Mac is skipped for MAC_DOWN_MS (a 404 is an answer).
#define MAC_DOWN_MS 30000
static volatile int64_t s_mac_down_until;
static bool mac_down(void) { return now_ms() < s_mac_down_until; }
// When the Mac last answered, and the last answer's status: a Recent tap goes to the Mac first
// while it's been answering (MAC_FRESH_MS), see J_PLAY
#define MAC_FRESH_MS 60000
static volatile int64_t s_mac_ok_at;
static int s_last_status;
static bool mac_fresh(void) { return s_mac_ok_at && !mac_down() && now_ms() - s_mac_ok_at < MAC_FRESH_MS; }

// GET or POST (no body). Returns bytes read, -1 on failure (at once while the Mac is down).
static int request_to(const char *path, esp_http_client_method_t m, char *out, int cap, int timeout, bool force);
static int request(const char *path, esp_http_client_method_t m, char *out, int cap, int timeout)
{
    return request_to(path, m, out, cap, timeout, false);
}
static int request_to(const char *path, esp_http_client_method_t m, char *out, int cap, int timeout, bool force)
{
    if (!force && mac_down()) return -1;
    sync_seal_t *seal = NULL;
    esp_http_client_handle_t c = client(path, m, timeout, false, &seal);
    if (!c) return -1;
    int got = -1;
    bool answered = false;
    s_last_status = 0;
    if (esp_http_client_open(c, 0) == ESP_OK && sync_http_write(c, seal, NULL, 0, true)) {
        answered = esp_http_client_fetch_headers(c) >= 0;
        if (answered) s_last_status = esp_http_client_get_status_code(c);
        if (answered && s_last_status == 200) {
            got = 0;
            int k;
            while (got < cap - 1 && (k = sync_http_read(c, seal, out + got, cap - 1 - got)) > 0) got += k;
            out[got] = 0;
            if (!sync_http_complete(seal) && got < cap - 1) got = -1;
        }
    }
    esp_http_client_cleanup(c);
    sync_http_done(&seal);
    if (!answered) {
        if (!mac_down()) ESP_LOGI(TAG, "the Mac didn't answer: skipped for %d s", MAC_DOWN_MS / 1000);
        s_mac_down_until = now_ms() + MAC_DOWN_MS;
    } else { s_mac_down_until = 0; s_mac_ok_at = now_ms(); }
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
    copy_str(w->transport, sizeof(w->transport), JS(n, "transport"));   // the speakers' own word (direct only)
    copy_str(w->scheme, sizeof(w->scheme), JS(n, "scheme"));
    copy_str(w->repeat, sizeof(w->repeat), JS(n, "repeat"));
    copy_str(w->error, sizeof(w->error), JS(n, "error"));
    w->shuffle = cJSON_IsTrue(JS(n, "shuffle"));
    w->pos = cJSON_IsNumber(JS(n, "pos")) ? JS(n, "pos")->valueint : 0;
    w->dur = cJSON_IsNumber(JS(n, "dur")) ? JS(n, "dur")->valueint : 0;
    const cJSON *v = JS(n, "volume");
    if (!s_vol_held) w->volume = cJSON_IsNumber(v) ? v->valueint : 0;
    if (s_vol_held) return;   // the Volume panel's numbers stay under the finger
    w->nmem = 0;
    const cJSON *m;
    cJSON_ArrayForEach(m, JS(n, "members")) {
        if (w->nmem >= MAX_MEMBERS) break;
        copy_str(w->mem[w->nmem].name, sizeof(w->mem[0].name), JS(m, "name"));
        const cJSON *mv = JS(m, "volume");
        w->mem[w->nmem++].volume = cJSON_IsNumber(mv) ? mv->valueint : 0;
    }
}

// the answer to GET /music and every POST: {now, rooms, everywhere, any_playing}
// The rooms' limits from a Mac answer ("volume_limits": the summary's, or /music/limits on its own). Only a new
// line that parses is taken and kept in NVS; anything else (no answer, no line, a bad one) keeps what Puffs has.
static void caps_take(const cJSON *j)
{
    const cJSON *lim = JS(j, "volume_limits");
    if (!cJSON_IsString(lim) || !strcmp(lim->valuestring, s_caps_line) || !sp_caps_set(lim->valuestring)) return;
    snprintf(s_caps_line, sizeof(s_caps_line), "%s", lim->valuestring);
    nvs_handle_t h;
    if (nvs_open("puffs", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, CAPS_NVS_KEY, s_caps_line);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Sonos volume limits from the Mac: %s", s_caps_line);
}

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
    if (cJSON_IsNumber(JS(j, "volume_max"))) s_vol_cap = JS(j, "volume_max")->valueint;   // this group's limit
    caps_take(j);   // every room's limit (the Mac's config), when the summary carries it
    const cJSON *hosts = JS(j, "hosts");   // the speakers the Mac knows: the keychain asks them itself from now on
    if (cJSON_IsArray(hosts)) {
        const char *ips[16];
        int nh = 0;
        cJSON_ArrayForEach(it, hosts) if (cJSON_IsString(it) && nh < 16) ips[nh++] = it->valuestring;
        xSemaphoreGive(s_mu);
        sd_learn(ips, nh);
        xSemaphoreTake(s_mu, portMAX_DELAY);
    }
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
        // where it last played: every room ("Office + 4", owner 11 Dec 11:16), else the one room
        copy_str(r->room, sizeof(r->room), JS(it, cJSON_IsString(JS(it, "rooms")) && *JS(it, "rooms")->valuestring ? "rooms" : "room"));
        r->playing = cJSON_IsTrue(JS(it, "playing"));
    }
    bool pl[MAX_REC];
    for (int i = 0; i < s_d->nrec; i++) pl[i] = s_d->rec[i].playing;
    int k = music_playing_index(pl, s_d->nrec);   // the one playing now first (owner, 11 Dec 12:37)
    if (k > 0) {
        mrec_t top = s_d->rec[k];
        memmove(&s_d->rec[1], &s_d->rec[0], sizeof(mrec_t) * k);
        s_d->rec[0] = top;
    }
    s_d->fresh_rec = true;
    xSemaphoreGive(s_mu);
    cJSON_Delete(j);
}

// ------------------------------------------------------------------ worker
typedef enum { J_STATE, J_RECENTS, J_ACT, J_PLAY, J_ROOM, J_WAKE, J_CARD, J_SVOL, J_VOICE, J_LIMITS } jkind_t;
typedef struct { jkind_t k; char a[16]; char v[44]; } job_t;
static QueueHandle_t s_q;

static bool post_job(jkind_t k, const char *a, const char *v)
{
    job_t j = { .k = k };
    snprintf(j.a, sizeof(j.a), "%s", a ? a : "");
    snprintf(j.v, sizeof(j.v), "%s", v ? v : "");
    // a tap's play goes ahead of the background jobs (owner, 19 Dec 7:55 AM: too slow to tell it worked)
    BaseType_t ok = !s_q ? pdTRUE : k == J_PLAY ? xQueueSendToFront(s_q, &j, 0) : xQueueSend(s_q, &j, 0);
    if (ok != pdTRUE) ESP_LOGW(TAG, "busy: job %d dropped", k);
    return ok == pdTRUE;
}
// the group volume to the speakers: at most one command queued or on its way (a held ring sends no faster than the
// speakers answer); the worker counts each one done, sent or not
static volatile uint32_t s_vol_sent, s_vol_done;
static bool vol_in_flight(void) { return s_vol_sent != s_vol_done; }
static int s_vol_final = -1;   // a held ring's last volume, sent on release (LVGL task)
#define RING_SEND_MS 300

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

// Covers come as JPEGs (20 Dec: 176 px is ~14 KB instead of 62, 92 px ~6 instead of 17; on weak Wi-Fi
// each took 2-14 s) and are kept as they came, so opening Music again, or an earlier song, asks for nothing.
#define JPG_KEEP (96 * 1024)   // ~8 Recent covers and 3 songs
// What Music's pictures leave free (27 Dec 14:42: the Recent covers, 17 KB each, the kept JPEGs and the art took PSRAM
// from 307 to 30 KB within 4 s of opening; the face couldn't come back after): a Recent or chat card's cover, and the
// kept JPEGs, only while PSRAM's largest piece keeps this much over them (asked again after PIC_RETRY_MS)
#define MUSIC_PIC_FLOOR (160 * 1024)
// Its block is taken at the first cover while Music is open and given back as it closes, unless there's plenty of
// room (music_keep_on_close: Faces needs one big piece of PSRAM). Without it every cover still loads, chat
// cards' too: just not kept. s_mu guards it (the UI task frees it; the worker copies out and in).
static music_ring_t s_jpg;
static uint8_t *jpg_kept(uint32_t key, int n, int *len)   // a copy, freed by the caller, or NULL
{
    uint8_t *out = NULL;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const uint8_t *k = music_ring_get(&s_jpg, key, n, len);
    if (k && (out = heap_caps_malloc(*len, MALLOC_CAP_SPIRAM))) memcpy(out, k, *len);
    xSemaphoreGive(s_mu);
    return out;
}
static void jpg_keep(uint32_t key, int n, const uint8_t *d, int len)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    // only with room to spare (27 Dec 14:42: Music open with Sonos playing took PSRAM 307 -> 30 KB in 4 s, then the face
    // couldn't come back): the covers still load without it, just not kept
    if (!s_jpg.buf && s_open && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= JPG_KEEP + MUSIC_PIC_FLOOR &&
        (s_jpg.buf = heap_caps_malloc(JPG_KEEP, MALLOC_CAP_SPIRAM))) s_jpg.cap = JPG_KEEP;
    music_ring_put(&s_jpg, key, n, d, len);   // no block: does nothing
    xSemaphoreGive(s_mu);
}
static void jpg_drop(void)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    heap_caps_free(s_jpg.buf);
    s_jpg = (music_ring_t){ 0 };
    xSemaphoreGive(s_mu);
}
static bool s_jpg_off;   // one wouldn't decode: raw pixels from here on

// A cover's JPEG -> n x n RGB565. Its side is n rounded up to 8 (the decoder's blocks): the extra is left
// out. To RGB888 and packed here, as camplay.c does: the decoder's own 565 looked wrong on the glass.
static bool jpg_decode(const uint8_t *in, int len, uint16_t *px, int n)
{
    int side = (n + 7) & ~7, need = 0, count = 0, y = 0;
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB888;
    cfg.block_enable = true;
    jpeg_dec_handle_t h = NULL;
    if (jpeg_dec_open(&cfg, &h) != JPEG_ERR_OK) return false;
    jpeg_dec_io_t io = { .inbuf = (uint8_t *)in, .inbuf_len = len };
    jpeg_dec_header_info_t info;
    uint8_t *blk = NULL;
    bool ok = jpeg_dec_parse_header(h, &io, &info) == JPEG_ERR_OK && info.width == side && info.height == side &&
              jpeg_dec_get_outbuf_len(h, &need) == JPEG_ERR_OK && need > 0 &&
              jpeg_dec_get_process_count(h, &count) == JPEG_ERR_OK && count > 0 &&
              (blk = heap_caps_aligned_calloc(16, 1, need, MALLOC_CAP_SPIRAM)) != NULL;
    for (int k = 0; ok && k < count; k++) {
        io.outbuf = blk;
        if (jpeg_dec_process(h, &io) != JPEG_ERR_OK) { ok = false; break; }
        for (int r = 0; r < io.out_size / (side * 3) && y < n; r++, y++) {
            const uint8_t *c = blk + r * side * 3;
            for (int x = 0; x < n; x++, c += 3)
                px[y * n + x] = (uint16_t)(((c[0] & 0xF8) << 8) | ((c[1] & 0xFC) << 3) | (c[2] >> 3));
        }
    }
    heap_caps_free(blk);
    jpeg_dec_close(h);
    return ok && y == n;
}

// Covers without the Mac (owner, 22 Dec 8:54 AM). Each one that comes is kept on the SD card too, so after a restart, or
// with the Mac off, it's read from there and asked of nobody. A new song's with the Mac off comes from the speaker's own
// picture link. COVERS files, by the picture's key: a new one takes an old one's place, nothing to tidy.
#define COVERS      128
#define COVER_DIR   STORAGE_ROOT "/puffs/covers"
#define COVER_MAX   (256 * 1024)
typedef struct { char mark[4]; uint32_t key; int32_t n, len; } cover_head_t;   // mark "PCV1"
static void cover_path(char *p, size_t n, uint32_t key, int side) { snprintf(p, n, COVER_DIR "/%u.cov", (unsigned)((key + side) % COVERS)); }
static void cover_keep(uint32_t key, int n, const uint8_t *jpg, int len)
{
    if (!storage_ready()) return;
    char p[64];
    cover_path(p, sizeof(p), key, n);
    mkdir(STORAGE_ROOT "/puffs", 0775);
    mkdir(COVER_DIR, 0775);
    cover_head_t h = { { 'P', 'C', 'V', '1' }, key, n, len };
    FILE *f = fopen(p, "wb");
    if (!f) return;
    bool ok = fwrite(&h, sizeof(h), 1, f) == 1 && fwrite(jpg, 1, len, f) == (size_t)len;
    if (fclose(f) != 0 || !ok) unlink(p);   // half a cover is none
}
static uint8_t *cover_kept(uint32_t key, int n, int *len)   // freed by the caller, or NULL
{
    char p[64];
    cover_path(p, sizeof(p), key, n);
    FILE *f = storage_ready() ? fopen(p, "rb") : NULL;
    if (!f) return NULL;
    cover_head_t h;
    uint8_t *b = NULL;
    if (fread(&h, sizeof(h), 1, f) == 1 && !memcmp(h.mark, "PCV1", 4) && h.key == key && h.n == n && h.len > 4 && h.len <= COVER_MAX &&
        (b = heap_caps_malloc(h.len, MALLOC_CAP_SPIRAM)) && fread(b, 1, h.len, f) != (size_t)h.len) {
        heap_caps_free(b);
        b = NULL;
    }
    fclose(f);
    if (b) *len = h.len;
    return b;
}
static bool cover_decode(const uint8_t *jpg, int len, uint16_t *px, int n)   // the Mac's own size, or the speaker's bigger one
{
    return jpg_decode(jpg, len, px, n) || camplay_decode_scaled(jpg, len, px, n);
}
// The speaker's own picture (http://<speaker>:1400/getaa...), whole, as it comes. Never another address: what a song's
// metadata links to is asked of the Mac alone
static uint8_t *cover_from_speaker(const char *url, int *len)
{
    char ip[16] = "";
    if (sscanf(url, "http://%15[0-9.]:1400/", ip) != 1 || !sp_is_ip(ip) || strncmp(url + 7 + strlen(ip), ":1400/", 6) || !sd_heap_ok()) return NULL;
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = 4000, .buffer_size = 2048, .buffer_size_tx = 1024, .disable_auto_redirect = true };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return NULL;
    uint8_t *b = NULL;
    int n = 0, k = 0;
    if (esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 && esp_http_client_get_status_code(c) == 200) {
        int cap = 0;
        for (;;) {
            if (n == cap) {
                uint8_t *g = cap < COVER_MAX ? heap_caps_realloc(b, cap + 64 * 1024, MALLOC_CAP_SPIRAM) : NULL;
                if (!g) { n = 0; break; }
                b = g;
                cap += 64 * 1024;
            }
            if ((k = esp_http_client_read(c, (char *)b + n, cap - n)) <= 0) break;
            n += k;
        }
        if (k < 0 || !esp_http_client_is_complete_data_received(c)) n = 0;
    }
    esp_http_client_cleanup(c);
    if (n <= 4) { heap_caps_free(b); return NULL; }
    *len = n;
    return b;
}

// one picture, n x n, into the inbox for the UI: kept from before, else from the bridge (a JPEG, or raw
// RGB565 from a bridge not restarted since 20 Dec)
static bool fetch_pic(const char *id, const char *size, int n, bool card)
{
    if (!*id) return false;
    int bytes = n * n * 2, len = 0;
    uint32_t key = music_pic_key(id);
    int64_t t0 = now_ms();
    if (n != ART_N && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < (size_t)bytes + MUSIC_PIC_FLOOR) {
        ESP_LOGW(TAG, "picture %.16s at %s: PSRAM short, later", id, size);
        return false;
    }
    uint16_t *px = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
    if (!px) { ESP_LOGW(TAG, "picture %.16s at %s: no PSRAM for %d bytes", id, size, bytes); return false; }
    uint8_t *kept = jpg_kept(key, n, &len);
    bool ok = kept && cover_decode(kept, len, px, n);
    uint8_t src = ok ? PIC_KEPT : PIC_CARD;
    heap_caps_free(kept);
    if (!ok && (kept = cover_kept(key, n, &len))) {   // from the SD card
        ok = cover_decode(kept, len, px, n);
        if (ok && len <= JPG_KEEP / 4) jpg_keep(key, n, kept, len);
        heap_caps_free(kept);
    }
    if (!ok) {
        src = PIC_BRIDGE;
        static char path[1300];   // worker task only; PSRAM (extram.lf)
        const char *f = s_jpg_off ? "" : "&f=jpg";
        if (!strncmp(id, "http", 4)) {   // direct: the speaker's own link; the Mac fetches and shrinks it
            static char enc[1200];
            url_encode(enc, sizeof(enc), id);
            snprintf(path, sizeof(path), "/music/art?s=%s%s&u=%s", size, f, enc);
        } else snprintf(path, sizeof(path), "/music/art?id=%s&s=%s%s", id, size, f);
        uint8_t *in = heap_caps_malloc(bytes + 1, MALLOC_CAP_SPIRAM);
        int got = in ? request(path, HTTP_METHOD_GET, (char *)in, bytes + 1, 6000) : -1;
        int64_t t1 = now_ms();
        if (got == bytes) { memcpy(px, in, bytes); ok = true; }
        else if (got > 4 && in[0] == 0xFF && in[1] == 0xD8) {
            ok = jpg_decode(in, got, px, n);
            if (ok) cover_keep(key, n, in, got);
            if (ok) jpg_keep(key, n, in, got);
            else { s_jpg_off = true; ESP_LOGW(TAG, "a cover's JPEG wouldn't decode: raw ones from now on"); }
        }
        heap_caps_free(in);
        if (!ok && got < 0 && (in = cover_from_speaker(id, &got))) {   // no Mac: the speaker has it, bigger
            ok = cover_decode(in, got, px, n);
            if (ok) cover_keep(key, n, in, got);
            heap_caps_free(in);
        }
        if (ok) ESP_LOGI(TAG, "picture %.16s at %s: %d bytes in %d ms, shown after %d more", id, size, got,
                         (int)(t1 - t0), (int)(now_ms() - t1));
        else ESP_LOGW(TAG, "picture %.16s at %s: no cover (%d bytes from the Mac)", id, size, got);   // the bridge's "art:" line says why
    }
    if (ok && inbox_put(id, key, n, px, card, src)) return true;
    if (ok) ESP_LOGW(TAG, "picture %.16s at %s: the inbox is full", id, size);
    heap_caps_free(px);
    return false;
}

// The chat card's covers (16 Dec: the card showed its note glyph). Each card asks once; one that
// fails (the answer's stream still holds the Mac and the TLS memory, or the bridge has no 92 yet)
// is asked again a few times, retries only once the answer is done, with the 220 shrunk as the
// fallback, like Now playing. Worker task only.
#define CC_WANT  4
#define CC_TRIES 4
static struct { char id[16]; int tries; int64_t at; } s_ccw[CC_WANT];
static void cc_want(const char *id)
{
    if (!id || !*id || strlen(id) >= sizeof(s_ccw[0].id)) return;
    int slot = 0;
    for (int i = 0; i < CC_WANT; i++) {
        if (!strcmp(s_ccw[i].id, id)) return;                  // already wanted
        if (!*s_ccw[i].id) slot = i;
    }
    snprintf(s_ccw[slot].id, sizeof(s_ccw[slot].id), "%s", id);
    s_ccw[slot].tries = 0;
    s_ccw[slot].at = 0;
}
static void cc_fetch_due(void)   // one cover a pass
{
    int64_t t = now_ms();
    for (int i = 0; i < CC_WANT; i++) {
        if (!*s_ccw[i].id || t < s_ccw[i].at) continue;
        if (s_ccw[i].tries && talk_busy()) continue;           // a retry waits for the answer to end
        bool ok = fetch_pic(s_ccw[i].id, "92", CARD_N, true);
        ESP_LOGI(TAG, "chat card: cover %s fetch %s (try %d)", s_ccw[i].id, ok ? "ok" : "fail", s_ccw[i].tries + 1);
        if (ok || ++s_ccw[i].tries >= CC_TRIES) s_ccw[i].id[0] = 0;
        else s_ccw[i].at = t + 4000LL * s_ccw[i].tries;
        return;
    }
}

// what the UI has (or is getting): the worker asks for each picture once. One that
// fails waits PIC_RETRY_MS before it's asked for again and never holds up the rest
// (11 Dec: the playing track's picture failed, was asked for again every pass, and
// so the Recent pictures were never asked for at all).
static char s_have_art[SP_ART_URL];
// The playing song's cover for Music's next open (27 Dec 16:56 ladder): ART_N x ART_N (~38 KB) taken once at boot
// (music_init, from PSRAM's top) and never freed, outside any pool, so it can't split PSRAM. Music's other pictures,
// the ring cache, the bands, the thumbnails and the kept JPEGs all go as it closes; this one is shown on Music's
// first frame when it is still the playing song's (else that song's cover comes from the card copy or the bridge)
static uint16_t *s_cfix;
static uint32_t s_cfix_key;              // whose cover it holds (0: none). UI task only
static volatile uint32_t s_cfix_shown;   // this open's cover is the block's: the worker asks for nothing for that key
static int64_t s_open_us;                // Music opened, till its cover is on the glass ("music cover: N ms from open")
#define WANT_THUMBS MAX_REC
static volatile int s_rec_from;   // the first Recent card whose cover is wanted (music_tick follows the scroll)
static char s_have_thumb[WANT_THUMBS][16];
#define PIC_RETRY_MS 30000
static int64_t s_art_retry, s_thumb_retry[WANT_THUMBS];
// a Recent tap (owner, 19 Dec 7:55 AM): the worker's answer, 1 playing / -1 couldn't; and a few
// seconds of quick polls after it so the new song's name and cover come in at once
static volatile int s_play_res;
static struct { bool on; char title[96]; char art[320]; int64_t t0; } s_pend;   // a tapped Recent, till it plays
#define PEND_MAX_MS 20000   // never stuck on "Starting…"
static volatile int64_t s_fast_until;
#define FAST_POLL_MS    4000
#define FAST_POLL_EVERY 400

// ---- the Recent list: from the Mac (it logs what plays all day), kept on the card so it
// still shows, and still plays (straight on the speakers), with the Mac off
#define REC_CACHE STORAGE_ROOT "/puffs/music_recents.json"
// PSRAM is short (11 Dec 9:37: 2 KB free with Music open): 32 KB for the bridge's answers, and
// the Recent list's copy exactly as big as the list
#define MBUF (32 * 1024)
static char *s_rec_json;    // PSRAM: the last list, for its play info
static void recents_keep(const char *buf, bool save)
{
    size_t n = strlen(buf) + 1;
    char *copy = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (copy) {
        memcpy(copy, buf, n);
        heap_caps_free(s_rec_json);
        s_rec_json = copy;
    }
    if (save && storage_ready()) {
        FILE *f = fopen(REC_CACHE, "w");
        if (f) { fputs(buf, f); fclose(f); }
    }
}
static bool recents_from_card(char *buf)
{
    if (!storage_ready()) return false;
    FILE *f = fopen(REC_CACHE, "r");
    if (!f) return false;
    size_t n = fread(buf, 1, MBUF - 1, f);
    fclose(f);
    buf[n] = 0;
    return n > 0;
}
// the list for the glass: its play info left out first, so building it takes no internal RAM
// for ~16 metadata strings (cJSON keeps strings under 1 KB in internal RAM)
static void recents_show(char *buf)
{
    sp_json_drop(buf, "meta");
    sp_json_drop(buf, "uri");
    parse_recents(buf);
}
// a Recent entry's play info (uri + metadata), by id, read straight from the saved list (PSRAM)
static char s_play_uri[600], s_play_meta[3072], s_play_room[40], s_play_group[256];   // PSRAM (extram.lf)
// The room Music controls now (the chip): the speakers' own pick when Puffs talks to them, else the Mac's
static void here_room(char *out, size_t n)
{
    out[0] = 0;
    if (sd_ready() && *sd_room()) { snprintf(out, n, "%s", sd_room()); return; }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(out, n, "%s", s_d->now.room);
    xSemaphoreGive(s_mu);
}

static bool recent_uri(const char *id)
{
    if (!s_rec_json || !sp_json_item_str(s_rec_json, id, "uri", s_play_uri, sizeof(s_play_uri)) || !*s_play_uri) return false;
    sp_json_item_str(s_rec_json, id, "meta", s_play_meta, sizeof(s_play_meta));   // "" when there's none
    sp_json_item_str(s_rec_json, id, "room", s_play_room, sizeof(s_play_room));
    sp_json_item_str(s_rec_json, id, "group", s_play_group, sizeof(s_play_group));   // "Office|Bedroom|..."
    return true;
}
// the newest Recent entry's id (to start something when the speakers have nothing loaded)
static bool newest_recent(char *id, size_t n)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool ok = s_d->nrec > 0;
    if (ok) snprintf(id, n, "%s", s_d->rec[0].id);
    xSemaphoreGive(s_mu);
    return ok;
}

// a speaker's refusal, as a plain line on Now playing until the next update (details in the log)
static void refused_line(const char *what)
{
    char svc[64];
    if (!strcmp(what, "Couldn't play that") && sp_service_line(s_play_uri, svc, sizeof(svc))) {
        xSemaphoreTake(s_mu, portMAX_DELAY);   // the service's sign-in, most likely (11 Dec 10:41)
        snprintf(s_d->now.error, sizeof(s_d->now.error), "%s", svc);
        s_d->now.ok = false;
        s_d->fresh_now = true;
        xSemaphoreGive(s_mu);
        return;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const char *r = sd_room();   // the room it was sent to, as the chip shows it
    snprintf(s_d->now.error, sizeof(s_d->now.error), "%s%s%s", what, *r ? " on " : "", r);
    s_d->now.ok = false;
    s_d->fresh_now = true;
    xSemaphoreGive(s_mu);
}

// now playing, straight from the speakers; false = they can't be reached (ask the Mac)
static bool direct_state(char *buf)
{
    static bool measured;
    size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    int n = sd_summary(buf, MBUF, vp_open_flag);
    if (!measured && n > 0) {   // what one round with the speakers costs in internal RAM
        measured = true;
        ESP_LOGI(TAG, "direct: internal RAM %u free before, %u after (min ever %u)", (unsigned)before,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    }
    return n > 0 && parse_summary(buf);
}

// ---- asked by voice in a call with the Mac off (owner, 22 Dec 8:54 AM; live_tools.c)
#define VOICE_WAIT_MS 25000        // the speakers' own time-outs add up to less
#define VOICE_STEP    6            // louder, quieter: as the Mac's (puffs_sonos.py)
static struct { char action[12], room[40], query[80], text[600], group[SF_GROUP_MAX]; int value; unsigned seq; } s_voice;   // s_mu
static SemaphoreHandle_t s_voice_done, s_voice_one;   // one asks at a time: a call, or the music that waited for its end

static void voice_now(char *out, size_t n)   // what's playing, from the last answer
{
    const mnow_t *w = &s_d->now;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool on = !strcmp(w->state, "playing");
    if (!*w->title && !on) snprintf(out, n, "Nothing is playing in %s. Volume %d of %d.", w->room, w->volume, VOL_CAP);
    else snprintf(out, n, "%s in %s: %s%s%s%s%s%s. Volume %d of %d.", on ? "Playing" : "Paused", w->room, *w->title ? w->title : "something",
                  *w->artist ? " by " : "", w->artist, *w->container ? " (" : "", w->container, *w->container ? ")" : "", w->volume, VOL_CAP);
    xSemaphoreGive(s_mu);
}
static void voice_play(const char *query, char *buf, char *out, size_t n)   // a Recent entry by its name
{
    if (!s_rec_json && recents_from_card(buf)) { recents_keep(buf, false); recents_show(buf); }
    char id[12] = "", title[64] = "", some[260] = "";
    int best = MUSIC_MATCH_OK - 1;
    size_t k = 0;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (int i = 0; i < s_d->nrec; i++) {   // the newest first: a tie goes to it
        int m = music_match(query, s_d->rec[i].title);
        if (m > best) { best = m; snprintf(id, sizeof(id), "%s", s_d->rec[i].id); snprintf(title, sizeof(title), "%s", s_d->rec[i].title); }
        if (i < 5 && k + 70 < sizeof(some)) k += snprintf(some + k, sizeof(some) - k, "%s%s", k ? "; " : "", s_d->rec[i].title);
    }
    xSemaphoreGive(s_mu);
    if (!*id) {
        if (*some) snprintf(out, n, "Not played. With the Mac off, only what was played recently can be started, and nothing there matches. Recent: %s.", some);
        else snprintf(out, n, "Not played. There's no Recent list on Puffs yet; the Mac makes it.");
        return;
    }
    char where[40];
    snprintf(where, sizeof(where), "%s", sd_room());
    bool ok = recent_uri(id) && sd_play(s_play_uri, s_play_meta, where, NULL);   // the room they said, else the one picked in Music, as a tap does
    if (ok) {
        s_fast_until = now_ms() + FAST_POLL_MS;
        snprintf(out, n, "Started %s in %s.", title, sd_room());
    } else snprintf(out, n, "%s didn't start: %s.", title, sd_refused() ? "the speakers refused it" : "the speakers didn't answer");
}
// ---- any music by name (sonos_find.h): this worker finds the room, the caller's task asks Sonos, this worker then
// asks the speaker itself. The search never holds the worker up, so the Music app goes on meanwhile
#define HEARD_MS  15000            // a streaming playlist takes the speaker a few seconds, a sleepy amplifier more
#define HEARD_WAIT_MS 35000        // and its last question's own time-outs
#define HEARD_GAP 700
#define HEARD_LOGS 6
#define FIND_MS   20000            // the search itself, sign-in and all
#define ANY_MS    32000            // all of it but the listening: past this nothing more is started
static char s_find_was[224], s_find_group[SF_GROUP_MAX];   // what the room played before, and the group asked for (worker only)
static void find_now(char *out, size_t n, bool *playing)
{
    const mnow_t *w = &s_d->now;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    *playing = !strcmp(w->state, "playing");
    snprintf(out, n, "%s|%s|%s", w->title, w->artist, w->container);
    xSemaphoreGive(s_mu);
}
static void voice_find(const char *query, char *buf, char *out, size_t n)   // out "": Sonos is to be asked, for group
{
    if (!s_rec_json && recents_from_card(buf)) { recents_keep(buf, false); recents_show(buf); }
    char title[64] = "", group[SF_GROUP_MAX];
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (int i = 0; i < s_d->nrec && !*title; i++) if (sf_same(query, s_d->rec[i].title)) snprintf(title, sizeof(title), "%s", s_d->rec[i].title);
    xSemaphoreGive(s_mu);
    if (*title) {   // surely that one: at once, as before, without asking Sonos
        voice_play(title, buf, out, n);
        if (!strncmp(out, "Started ", 8)) return;
    }
    bool on;
    find_now(s_find_was, sizeof(s_find_was), &on);
    if (!on) s_find_was[0] = 0;
    out[0] = 0;
    if (!sd_group_id(group, sizeof(group))) { snprintf(out, n, "The speakers didn't answer. Nothing changed."); return; }
    snprintf(s_find_group, sizeof(s_find_group), "%s", group);
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(s_voice.group, sizeof(s_voice.group), "%s", group);
    snprintf(s_voice.room, sizeof(s_voice.room), "%s", sd_room());
    xSemaphoreGive(s_mu);
}
static void voice_heard(const char *room, char *buf, char *out, size_t n)   // Sonos took it: does the speaker play something new?
{
    char is[224] = "";
    bool on = false, fresh = false, there = !*room;
    int asked = 0, answered = 0;
    int64_t t0 = now_ms();
    for (int64_t end = t0 + HEARD_MS; !fresh && now_ms() < end;) {
        asked++;
        sd_ask_again();   // a speaker busy with new music may miss a question: asked on, not given up on (27 Dec, 5 PM)
        sd_miss_clear();
        if (!there) there = sd_select(room);
        bool got = there && direct_state(buf);
        if (!got && asked <= HEARD_LOGS)   // each one that got no answer, and why (27 Dec 7:40 PM: 0 of 4, and nothing said why)
            use_log("sonos find: ask %d: %s", asked, *sd_miss() ? sd_miss() : there ? "no state" : "no such room");
        if (got) {
            answered++;
            find_now(is, sizeof(is), &on);
            fresh = on && is[0] != '|' && strcmp(is, s_find_was);
        }
        if (!fresh) vTaskDelay(pdMS_TO_TICKS(HEARD_GAP));
    }
    s_fast_until = now_ms() + FAST_POLL_MS;
    char group[SF_GROUP_MAX] = "";
    bool moved = !fresh && answered && sd_group_id(group, sizeof(group)) && strcmp(group, s_find_group);
    use_log("sonos find: listened %d ms, the speaker answered %d of %d: %s%s", (int)(now_ms() - t0), answered, asked,   // no names
            fresh ? "something new plays" : !answered ? "never" : on ? (is[0] == '|' ? "plays, no title" : "plays what it did before")
            : strcmp(is, "||") ? "loaded, not playing" : "nothing loaded", moved ? "; its group is another one now" : "");
    if (fresh) voice_now(out, n);
    else if (!answered) snprintf(out, n, "Sonos took it, but the speakers didn't answer, so it may or may not play. Don't say that it plays.");
    else if (on) snprintf(out, n, "Sonos took it, but %s still plays what it did before. It may already have been that, or it is slow to start.", sd_room());
    else snprintf(out, n, "Sonos took it, but %s isn't playing. Don't say that it plays.", sd_room());
}
static void voice_job(char *buf)
{
    static char action[12], said[40], query[80], out[600];   // worker task only; PSRAM (extram.lf)
    xSemaphoreTake(s_mu, portMAX_DELAY);
    unsigned seq = s_voice.seq;
    int value = s_voice.value;
    snprintf(action, sizeof(action), "%s", s_voice.action);
    snprintf(said, sizeof(said), "%s", s_voice.room);
    snprintf(query, sizeof(query), "%s", s_voice.query);
    s_voice.group[0] = 0;
    xSemaphoreGive(s_mu);
    int64_t t0 = now_ms();
    if (!strcmp(action, "heard")) { voice_heard(said, buf, out, sizeof(out)); goto done; }   // before the check below: one missed answer ended the listening
    if (!sd_ready() || !direct_state(buf)) { snprintf(out, sizeof(out), "The speakers didn't answer. Nothing changed."); goto done; }
    if (*said) {
        char names[MAX_ROOMS * 42] = "", pick[40] = "";
        int best = MUSIC_MATCH_OK - 1;
        size_t k = 0;
        xSemaphoreTake(s_mu, portMAX_DELAY);
        for (int i = 0; i < s_d->nr; i++) {
            int m = music_match(said, s_d->rooms[i].name);
            if (m > best || (m == best && *pick && strlen(s_d->rooms[i].name) < strlen(pick))) { best = m; snprintf(pick, sizeof(pick), "%s", s_d->rooms[i].name); }
            k += snprintf(names + k, sizeof(names) - k, "%s%s", k ? ", " : "", s_d->rooms[i].name);
        }
        xSemaphoreGive(s_mu);
        if (!*pick) { snprintf(out, sizeof(out), "Nothing changed: there's no speaker called %s. The rooms are %s.", said, names); goto done; }
        if (!sd_select(pick) || !direct_state(buf)) { snprintf(out, sizeof(out), "%s didn't answer. Nothing changed.", pick); goto done; }
    }
    if (!strcmp(action, "now")) voice_now(out, sizeof(out));
    else if (*query && (!strcmp(action, "find") || !strcmp(action, "play")) && sd_tv_on())   // never off a TV that is on
        snprintf(out, sizeof(out), "Not played: the TV is on in %s, so the music didn't start. Nothing changed.", sd_room());
    else if (!strcmp(action, "find")) voice_find(query, buf, out, sizeof(out));
    else if (!strcmp(action, "play") && *query) voice_play(query, buf, out, sizeof(out));
    else if (!strcmp(action, "louder") || !strcmp(action, "quieter") || !strcmp(action, "volume")) {
        int had = s_d->now.volume, up = !strcmp(action, "louder");
        int want = strcmp(action, "volume") ? had + (up ? VOICE_STEP : -VOICE_STEP) : value, set = sp_vol_clamp(want, s_vol_cap);
        char v[8];
        snprintf(v, sizeof(v), "%d", set);
        if (up && had >= VOL_CAP) snprintf(out, sizeof(out), "Not changed: %s is already at %d, and %d is as loud as Puffs goes.", sd_room(), had, VOL_CAP);
        else if (!sd_act("vol", v)) snprintf(out, sizeof(out), "The volume didn't change: the speakers didn't take it.");
        else snprintf(out, sizeof(out), "%s is at %d now (it was %d)%s.", sd_room(), set, had, want > set ? ", as loud as Puffs goes" : "");
    } else {
        static const char *const ACT[][3] = { { "play", "play", "Playing" }, { "pause", "pause", "Paused" },
                                              { "next", "next", "Skipped to the next one" }, { "previous", "prev", "Went back one" } };
        int i = 0;
        while (i < 4 && strcmp(action, ACT[i][0])) i++;
        if (i == 4) { snprintf(out, sizeof(out), "The speakers can't do that."); goto done; }
        bool ok = sd_act(ACT[i][1], NULL);
        if (!ok && !i && sd_nothing_loaded()) snprintf(out, sizeof(out), "Nothing is loaded in %s. Ask what they'd like: anything played recently can be started by name.", sd_room());
        else if (ok) snprintf(out, sizeof(out), "%s in %s.", ACT[i][2], sd_room());
        else snprintf(out, sizeof(out), "That didn't work: %s.", sd_refused() ? "the speakers refused it" : "the speakers didn't answer");
    }
    direct_state(buf);   // the Music app shows it too
done:
    ESP_LOGI(TAG, "by voice: %s in %d ms", action, (int)(now_ms() - t0));
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool mine = seq == s_voice.seq;   // (not given up on)
    if (mine) snprintf(s_voice.text, sizeof(s_voice.text), "%s", out);
    xSemaphoreGive(s_mu);
    if (mine) xSemaphoreGive(s_voice_done);
}

// false: no answer. group, where: what "find" settled on (or NULL)
static bool voice_ask_at(const char *action, const char *room, const char *query, int value, char *text, size_t n, char *group, char *where)
{
    snprintf(text, n, "The speakers didn't answer in time. It may or may not have happened.");
    if (!s_q || !s_voice_done || !s_voice_one) { snprintf(text, n, "The speakers can't be reached right now."); return false; }
    if (xSemaphoreTake(s_voice_one, pdMS_TO_TICKS(VOICE_WAIT_MS)) != pdTRUE) { snprintf(text, n, "The speakers are busy. Try again in a moment."); return false; }
    xSemaphoreTake(s_voice_done, 0);
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_voice.seq++;
    snprintf(s_voice.action, sizeof(s_voice.action), "%s", action);
    snprintf(s_voice.room, sizeof(s_voice.room), "%s", room);
    snprintf(s_voice.query, sizeof(s_voice.query), "%s", query);
    s_voice.value = value;
    xSemaphoreGive(s_mu);
    job_t j = { .k = J_VOICE };
    if (xQueueSendToFront(s_q, &j, pdMS_TO_TICKS(500)) != pdTRUE) { xSemaphoreGive(s_voice_one); snprintf(text, n, "The speakers are busy. Try again in a moment."); return false; }
    bool ok = xSemaphoreTake(s_voice_done, pdMS_TO_TICKS(!strcmp(action, "heard") ? HEARD_WAIT_MS : VOICE_WAIT_MS)) == pdTRUE;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (ok) snprintf(text, n, "%s", s_voice.text);
    if (group) snprintf(group, SF_GROUP_MAX, "%s", ok ? s_voice.group : "");
    if (where) snprintf(where, FIND_ROOM_MAX, "%s", s_voice.room);
    s_voice.seq++;   // a late answer is nobody's
    xSemaphoreGive(s_mu);
    xSemaphoreGive(s_voice_one);
    return ok;
}
static bool voice_ask(const char *action, const char *room, const char *query, int value, char *text, size_t n)
{
    return voice_ask_at(action, room, query, value, text, n, NULL, NULL);
}

#if CONFIG_PUFFS_LIVE_VOICE
// ---- the home pill for music asked for in a call that waits for its end (27 Dec: closing Messages
// seemed to cancel it, and nothing showed that it went on). An accepted request outlives Messages and the call; only
// "never mind" / pause, or a tap on the pill, lets it go. Questions still end with Messages (main.c).
#define PILL_ROOM_MAX  15                  // the pill's top-of-glass width: "Starting music in " and this much
#define PILL_DONE_MS   6000                // "Playing in Den" this long
#define PILL_FAIL_MS   9000                // a plain error this long
#define PILL_GONE_MS   (150 * 1000)        // the call long over and nothing ran: sonos_find let it go (LATER_KEEP_MS)
enum { PILL_OFF, PILL_WAIT, PILL_SHOWN };
static atomic_int s_pill;                  // PILL_WAIT: the request waits or runs; PILL_SHOWN: how it went, till s_pill_until
static atomic_bool s_pill_tap;             // tapped (LVGL's task); the main task acts on it
static char s_pill_room[PILL_ROOM_MAX + 1];
static int64_t s_pill_until, s_pill_over;  // the main task's
static void pill_tapped(void) { atomic_store(&s_pill_tap, true); }
static void pill_room(char *out, size_t n, const char *room)   // at most PILL_ROOM_MAX bytes, letters whole
{
    size_t k = strnlen(room, PILL_ROOM_MAX);
    while (k && ((unsigned char)room[k] & 0xC0) == 0x80) k--;   // not inside a letter
    snprintf(out, n, "%.*s", (int)k, room);
}
static void pill_wait(const char *room)    // any task
{
    char t[64];
    pill_room(s_pill_room, sizeof(s_pill_room), room);
    if (*s_pill_room) snprintf(t, sizeof(t), "Starting music in %s...", s_pill_room);
    else snprintf(t, sizeof(t), "Starting music...");
    atomic_store(&s_pill, PILL_WAIT);
    ui_status_music(t, pill_tapped);
}
static void pill_off(void) { atomic_store(&s_pill, PILL_OFF); ui_status_music(NULL, NULL); }
// "never mind", pause, the Mac's drop or the pill's tap: what waits for the call's end won't start. true: one waited
bool music_later_cancel(void)
{
    bool was = sonos_find_later_drop();
    if (was || atomic_load(&s_pill) == PILL_WAIT) pill_off();
    if (was) use_log("sonos find: the one that waited was cancelled");
    return was;
}
bool music_later_waiting(void) { return atomic_load(&s_pill) == PILL_WAIT; }

static void voice_wait(const char *room, const char *query, char *text, size_t n)   // no search beside a call: once it is over
{
    sonos_find_later(room, query);
    pill_wait(room);
    snprintf(text, n, "Not playing yet. Puffs looks for it and starts it%s%s by itself as soon as this call ends. Say that in one short "
             "sentence, and that they can hang up now. Never say that it plays, or that it was found.", *room ? " in " : "", room);
}
// The screen's words when it doesn't play and nobody listens any more (nav_toast: about 23 letters fit the glass)
static const char *voice_any(const char *room, const char *query, char *text, size_t n)   // any music by name, the switch on
{
    char group[SF_GROUP_MAX] = "", where[FIND_ROOM_MAX] = "";
    int64_t end = now_ms() + ANY_MS;
    if (live_busy() && !sd_heap_ok()) { voice_wait(room, query, text, n); return ""; }   // too little even for the speakers
    bool asked = voice_ask_at("find", room, query, 0, text, n, group, where);
    if (!strncmp(text, "Started ", 8)) sonos_find_later_drop();   // this one instead of one that waits
    if (!strncmp(text, "Not played: the TV", 18)) return "The TV is on there";
    if (!asked || *text) return "Speakers didn't answer";        // a Recent one started, or no such room
    int left = (int)(end - now_ms());
    find_t r = *group ? sonos_find(query, group, left < FIND_MS ? left : FIND_MS) : FIND_FAILED;
    if (r == FIND_STARTED || r == FIND_UNSURE) { voice_ask("heard", where, "", 0, text, n); return strstr(text, "speakers didn't answer") ? "Can't tell if it plays" : "That music didn't start"; }
    if (r == FIND_IN_CALL) { voice_wait(where, query, text, n); return ""; }
    if (r == FIND_NOT_FOUND) {
        snprintf(text, n, "Not played: Sonos couldn't find or start that. Nothing changed. Ask for another name for it; a room goes in room, never in query.");
        return "Sonos couldn't find it";
    }
    if (now_ms() < end - 5000) {                                       // Sonos can't be asked: what Puffs could do before
        voice_ask("play", room, query, 0, text, n);
        if (!strncmp(text, "Started ", 8)) return "";
    }
    static const struct { find_t r; const char *said, *shown; } WHY[] = {
        { FIND_NO_SIGNIN, "Puffs isn't signed in to Sonos yet, so it can only start music played recently, and that isn't there. Signing in is done once, on the Mac", "Sign in to Sonos first" },
        { FIND_SIGNIN_ENDED, "the Sonos sign-in ended; it has to be done again on the Mac", "Sonos sign-in ended" },
        { FIND_NO_MEMORY, "Puffs is too short of memory right now to search. Try again in a minute", "Puffs is low on memory" },
        { FIND_FAILED, "Sonos' music search didn't answer. Try again in a moment", "Sonos didn't answer" } };
    int i = 0;
    while (i < 3 && WHY[i].r != r) i++;
    snprintf(text, n, "Not played, nothing changed: %s.", WHY[i].said);
    return WHY[i].shown;
}

// ---- asked for in a call, now that it is over. If it doesn't play, the screen says so: nobody is listening any more
static char s_later_room[FIND_ROOM_MAX], s_later_query[FIND_QUERY_MAX], s_later_text[600];   // the task's while it runs; PSRAM (extram.lf)
static atomic_bool s_later_busy;
static const char *_Atomic s_later_why;   // what the screen says, or NULL
static atomic_bool s_later_played;          // it plays: the pill says so
static void later_task(void *arg)
{
    (void)arg;
    const char *why = voice_any(s_later_room, s_later_query, s_later_text, sizeof(s_later_text));
    bool on = !strncmp(s_later_text, "Playing ", 8) || !strncmp(s_later_text, "Started ", 8);
    bool waits = !strncmp(s_later_text, "Not playing yet.", 16);   // another call began: after that one
    use_log("sonos find: after the call, %s, stack left %u B", on ? "playing" : waits ? "waits again" : "not playing", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    if (!on && !waits) atomic_store(&s_later_why, *why ? why : "That music didn't start");
    if (on) atomic_store(&s_later_played, true);
    atomic_store(&s_later_busy, false);
    vTaskDeleteWithCaps(NULL);
}
static void pill_tick(const char *why)   // the main task
{
    int64_t now = now_ms();
    if (atomic_exchange(&s_pill_tap, false)) {
        if (music_later_cancel()) nav_toast("Music won't start");
        else if (atomic_load(&s_later_busy)) nav_toast("Already starting");
        else pill_off();
    }
    char t[64];
    if (atomic_exchange(&s_later_played, false)) {
        if (*s_pill_room) snprintf(t, sizeof(t), "Playing in %s", s_pill_room);
        else snprintf(t, sizeof(t), "Playing");
        atomic_store(&s_pill, PILL_SHOWN);
        ui_status_music(t, NULL);
        s_pill_until = now + PILL_DONE_MS;
    } else if (why && atomic_load(&s_pill) != PILL_OFF) {   // a plain error, as the toast says it
        atomic_store(&s_pill, PILL_SHOWN);
        ui_status_music(why, NULL);
        s_pill_until = now + PILL_FAIL_MS;
    }
    int p = atomic_load(&s_pill);
    if (p == PILL_SHOWN && now >= s_pill_until) pill_off();
    if (p != PILL_WAIT || live_busy() || atomic_load(&s_later_busy)) { s_pill_over = 0; return; }
    if (!s_pill_over) s_pill_over = now;
    else if (now - s_pill_over > PILL_GONE_MS) pill_off();   // never ran (no Wi-Fi, switched off): let go there too
}
void music_later_tick(void)
{
    const char *why = atomic_exchange(&s_later_why, NULL);
    if (why) nav_toast(why);
    pill_tick(why);
    if (atomic_load(&s_later_busy) || !sonos_find_later_due(s_later_room, s_later_query)) return;
    atomic_store(&s_later_busy, true);
    if (xTaskCreateWithCaps(later_task, "musiclater", 10240, NULL, 4, NULL, MALLOC_CAP_SPIRAM) == pdPASS) return;
    atomic_store(&s_later_busy, false);
    atomic_store(&s_later_why, "Puffs is low on memory");
}
#else
void music_later_tick(void) {}
bool music_later_cancel(void) { return false; }
bool music_later_waiting(void) { return false; }
#endif
void music_voice(const char *action, const char *room, const char *query, int value, char *text, size_t n)
{
#if CONFIG_PUFFS_LIVE_VOICE
    if (!strcmp(action, "cancel")) {   // "never mind" about music that waits for the call's end (27 Dec)
        snprintf(text, n, music_later_cancel() ? "Cancelled: the music that waited for the call's end won't start. Nothing else changed."
                                               : "Nothing was waiting to start. Nothing changed.");
        return;
    }
    if (sonos_find_on() && !strcmp(action, "play") && *query) {
        voice_any(room, query, text, n);
        // started now instead: the one that waited was let go, and its pill with it
        if ((!strncmp(text, "Started ", 8) || !strncmp(text, "Playing ", 8)) && atomic_load(&s_pill) == PILL_WAIT) pill_off();
        return;
    }
#endif
    voice_ask(action, room, query, value, text, n);
#if CONFIG_PUFFS_LIVE_VOICE
    if (!strcmp(action, "pause") && music_later_cancel()) strlcat(text, " The music that waited for the call's end won't start.", n);
#endif
}

static void worker(void *arg)
{
    char *buf = heap_caps_malloc(MBUF, MALLOC_CAP_SPIRAM);
    job_t j;
    int64_t next_state = 0;
    bool set_up = false;
    for (;;) {
        sd_bufs_idle();   // the speaker buffers (~47 KB) go once unused a while (27 Dec): taken again at the next request
        bool got_job = xQueueReceive(s_q, &j, pdMS_TO_TICKS(pwrsleep_light_on() ? 1000 : 250)) == pdTRUE;
        bool volj = got_job && j.k == J_ACT && !strcmp(j.a, "vol");
        if (!sync_connected()) { if (volj) s_vol_done++; continue; }   // the home Wi-Fi
        if (!set_up && storage_ready()) { sd_setup(); set_up = true; }
        static bool limits_asked;   // once Wi-Fi is up, then each time Music opens (music_shown)
        if (!limits_asked) { limits_asked = true; post_job(J_LIMITS, NULL, NULL); }
        if (!got_job) cc_fetch_due();   // a chat card's cover still to come (Music open or not)
        char path[224], enc[100];
        if (got_job) {
            int n = -1;
            bool direct = false;
            switch (j.k) {
            case J_STATE:
            case J_WAKE:
                if (j.k == J_WAKE && sd_refresh(false)) {   // the wake check, straight from the speakers
                    direct = true;
                    n = 1;
                    if (sd_any_playing()) { ESP_LOGI(TAG, "woke with music playing: Now playing"); s_want_open = true; }
                    break;
                }
                if ((direct = direct_state(buf))) { n = 1; break; }
                n = request("/music", HTTP_METHOD_GET, buf, MBUF, j.k == J_WAKE ? 2500 : 5000);
                if (n > 0 && parse_summary(buf) && j.k == J_WAKE && s_d->any_playing) {
                    ESP_LOGI(TAG, "woke with music playing: Now playing");
                    s_want_open = true;
                }
                break;
            case J_RECENTS:
                n = request("/music/recents", HTTP_METHOD_GET, buf, MBUF, 6000);
                if (n > 0) { recents_keep(buf, true); recents_show(buf); s_d->rec_never = false; }
                else if (!s_rec_json && recents_from_card(buf)) {   // the Mac is off: the list from the card
                    recents_keep(buf, false);
                    recents_show(buf);
                    s_d->rec_never = false;
                    n = 1;
                } else if (!s_rec_json) { s_d->rec_never = true; s_d->fresh_rec = true; }
                break;
            case J_ACT:
                if (sd_ready()) {
                    char rid[12];
                    bool ok = sd_act(j.a, j.v);
                    // nothing loaded on the speakers (empty queue): start the newest Recent entry
                    if (!ok && sd_nothing_loaded() && newest_recent(rid, sizeof(rid)) && recent_uri(rid)) {
                        ESP_LOGI(TAG, "%s: nothing loaded, playing the newest Recent entry", j.a);
                        ok = sd_play(s_play_uri, s_play_meta, s_play_room, s_play_group);
                    }
                    if (ok && !strcmp(j.a, "vol")) ESP_LOGD(TAG, "vol: speakers directly, done");   // a drag sends many
                    else ESP_LOGI(TAG, "%s: speakers directly, %s", j.a, ok ? "done" : sd_refused() ? "refused" : "no answer");
                    if (ok || sd_refused()) {
                        direct = true;
                        n = direct_state(buf) ? 1 : 0;
                        if (!ok) refused_line(!strcmp(j.a, "toggle") || !strcmp(j.a, "play") ? "Couldn't play" : "Couldn't do that");
                        break;
                    }
                }
                ESP_LOGI(TAG, "%s: through the Mac", j.a);
                snprintf(path, sizeof(path), "/music/act?a=%s&v=%s", j.a, j.v);
                n = request(path, HTTP_METHOD_POST, buf, MBUF, 6000);
                if (n > 0) parse_summary(buf);
                break;
            case J_PLAY: {
                // A Recent plays on the speakers Music controls now (the room chip, the Control picker), not
                // where it was played before: the chosen room is named to the Mac and to the speakers alike
                char here[48];
                here_room(here, sizeof(here));
                char henc[112] = "";
                if (*here) { url_encode(enc, sizeof(enc), here); snprintf(henc, sizeof(henc), "&room=%s", enc); }
                // The Mac first while it's been answering (owner, 20 Dec 12:20: a Recent took 30 s to
                // a minute). Once asked, the bridge had it playing in 2 s; the keychain's own try ran
                // ~16 s before it (weak Wi-Fi, rssi -78 to -88: a fresh download of every room's group
                // and a queue add that waits up to 10 s). The speakers directly when the Mac's away
                // or couldn't, and the Mac after them if it wasn't asked yet.
                bool mac_tried = false, played = false;
                if (mac_fresh()) {
                    ESP_LOGI(TAG, "Recent entry: through the Mac (it answered %d s ago), in %s", (int)((now_ms() - s_mac_ok_at) / 1000),
                             *here ? here : "its own room");
                    snprintf(path, sizeof(path), "/music/play?id=%s%s", j.v, henc);
                    n = request_to(path, HTTP_METHOD_POST, buf, MBUF, 8000, false);
                    mac_tried = true;
                    played = n > 0 || s_last_status == 200;   // a 200 cut short still played: not twice
                }
                // a Mac try with no answer at all (cut off mid-way) may already be playing: not the speakers on top
                if (!played && !(mac_tried && s_last_status == 0) && sd_ready() && recent_uri(j.v)) {
                    // the chosen room as it's grouped now; none known: where it played, with its old group
                    bool ok = *here ? sd_play(s_play_uri, s_play_meta, here, NULL) : sd_play(s_play_uri, s_play_meta, s_play_room, s_play_group);
                    ESP_LOGI(TAG, "Recent entry: speakers directly, %s", ok ? "done" : sd_refused() ? "refused" : "no answer");
                    if (ok) {
                        direct = true;
                        n = direct_state(buf) ? 1 : 0;
                        s_play_res = 1;
                        s_fast_until = now_ms() + FAST_POLL_MS;   // the new song's name and art, soon
                        post_job(J_RECENTS, NULL, NULL);   // the Mac notes it, if it's up
                        break;
                    }
                }
                if (!played && !mac_tried) {   // not reachable, or refused: the Mac also tries your matching Sonos Favorite
                    ESP_LOGI(TAG, "Recent entry: through the Mac");
                    snprintf(path, sizeof(path), "/music/play?id=%s%s", j.v, henc);
                    n = request_to(path, HTTP_METHOD_POST, buf, MBUF, 8000, true);   // tried even if it seemed asleep
                    played = n > 0 || s_last_status == 200;
                }
                if (played) {
                    if (n > 0) parse_summary(buf);
                    else n = 1;   // played, the summary just didn't all arrive: the polls bring it
                    s_play_res = 1;
                    s_fast_until = now_ms() + FAST_POLL_MS;
                } else {
                    direct = true;
                    n = direct_state(buf) ? 1 : 0;
                    refused_line("Couldn't play that");   // the line on Now playing; the tap's preview goes
                    s_play_res = -1;
                }
                post_job(J_RECENTS, NULL, NULL);
                break;
            }
            case J_ROOM:
                if (!strcmp(j.a, "toggle") && sd_ready() && sd_toggle_room(j.v)) { direct = true; n = direct_state(buf) ? 1 : 0; break; }
                if (!strcmp(j.a, "select") && sd_ready() && sd_select(j.v)) { direct = true; n = direct_state(buf) ? 1 : 0; break; }
                url_encode(enc, sizeof(enc), j.v);
                snprintf(path, sizeof(path), !strcmp(j.a, "everywhere") ? "/music/room?everywhere=1"
                         : !strcmp(j.a, "toggle") ? "/music/room?toggle=1&name=%s" : "/music/room?name=%s", enc);
                n = request(path, HTTP_METHOD_POST, buf, MBUF, 8000);
                if (n > 0) parse_summary(buf);
                post_job(J_RECENTS, NULL, NULL);   // "Plays in <rooms>"
                break;
            case J_SVOL:   // one speaker's own volume: a = the volume, v = the room
                if (sd_ready() && sd_svol(j.v, atoi(j.a))) { direct = true; n = 1; break; }
                url_encode(enc, sizeof(enc), j.v);
                snprintf(path, sizeof(path), "/music/act?a=svol&v=%s&room=%s", j.a, enc);
                n = request(path, HTTP_METHOD_POST, buf, MBUF, 6000);
                if (n > 0) parse_summary(buf);
                break;
            case J_VOICE:
                voice_job(buf);
                n = 1;
                break;
            case J_CARD:   // the chat card's cover: now, and again if that fails
                cc_want(j.v);
                cc_fetch_due();
                break;
            case J_LIMITS: {   // the rooms' limits, asked of the Mac on its own (the speakers answer the state, not this)
                n = request("/music/limits", HTTP_METHOD_GET, buf, MBUF, 3000);
                cJSON *lj = n > 0 ? cJSON_Parse(buf) : NULL;
                if (lj) caps_take(lj);   // the Mac off or no answer: quietly keeps the NVS ones
                cJSON_Delete(lj);
                break;
            }
            }
            if (n <= 0 && j.k != J_CARD && j.k != J_WAKE && j.k != J_RECENTS && j.k != J_LIMITS)
                ESP_LOGW(TAG, "%s didn't answer (job %d)", direct ? "the speakers" : "the Mac", j.k);
            if (j.k != J_CARD && j.k != J_LIMITS) next_state = now_ms() + (now_ms() < s_fast_until ? FAST_POLL_EVERY : 3000);
            if (volj) s_vol_done++;
            continue;
        }
        static int64_t next_home;   // on the pal: is Sonos playing? (then home is Now playing)
        if (!s_open && s_home_idle && now_ms() >= next_home && !talk_busy() && !pwrsleep_light_on()) {
            next_home = now_ms() + 15000;
            if (!direct_state(buf) && request("/music", HTTP_METHOD_GET, buf, MBUF, 4000) > 0) parse_summary(buf);
            continue;
        }
        if (!s_open) continue;
        if (now_ms() >= next_state && !talk_busy()) {   // now playing, every few seconds while it's up
            next_state = now_ms() + (now_ms() < s_fast_until ? FAST_POLL_EVERY : 3000);   // quicker just after a tap
            if (!direct_state(buf) && request("/music", HTTP_METHOD_GET, buf, MBUF, 5000) > 0) parse_summary(buf);
        }
        // pictures: the art (its colours are the backdrop too), then the Recent thumbnails, one per pass
        static char want[SP_ART_URL];
        xSemaphoreTake(s_mu, portMAX_DELAY);
        snprintf(want, sizeof(want), "%s", s_d->now.art);
        xSemaphoreGive(s_mu);
        int64_t t = now_ms();
        if (*want && strcmp(want, s_have_art) && s_cfix_shown && music_pic_key(want) == s_cfix_shown) {
            snprintf(s_have_art, sizeof(s_have_art), "%s", want);   // on the glass from the boot block already: nothing to ask
            continue;
        }
        if (*want && strcmp(want, s_have_art)) {   // kept from before: no asking
            uint16_t *px = pc_take(music_pic_key(want), ART_N);
            if (px && inbox_put(want, music_pic_key(want), ART_N, px, false, PIC_KEPT)) { snprintf(s_have_art, sizeof(s_have_art), "%s", want); continue; }
            if (px) pc_put(music_pic_key(want), ART_N, px);
        }
        if (*want && strcmp(want, s_have_art) && t >= s_art_retry) {
            snprintf(s_have_art, sizeof(s_have_art), "%s", want);
            if (!fetch_pic(want, "140", ART_N, false)) {
                s_have_art[0] = 0;
                s_art_retry = t + PIC_RETRY_MS;
            }
            continue;
        }
        // covers for the cards on screen and around them only (THUMB_SLOTS from s_rec_from), not
        // all 16: 80 px covers for every card would hold ~205 KB (13 Dec)
        int from = s_rec_from;
        for (int i = from; i < from + THUMB_SLOTS && i < WANT_THUMBS; i++) {
            bool have = false;
            xSemaphoreTake(s_mu, portMAX_DELAY);
            if (i < s_d->nrec) snprintf(want, sizeof(want), "%s", s_d->rec[i].art);
            else want[0] = 0;
            for (int k = 0; *want && k < WANT_THUMBS; k++) if (!strcmp(s_have_thumb[k], want)) { have = true; break; }
            if (*want && !have && t >= s_thumb_retry[i]) snprintf(s_have_thumb[i], sizeof(s_have_thumb[i]), "%s", want);
            xSemaphoreGive(s_mu);
            if (!*want || have || t < s_thumb_retry[i]) continue;
            if (!fetch_pic(want, "92", THUMB_N, false)) { s_have_thumb[i][0] = 0; s_thumb_retry[i] = t + PIC_RETRY_MS; }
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

// the press feel is ui_press.c, shared with every screen
// a touch that became a page swipe or a sheet is never also a tap on what it started on
static bool s_swiped;
static void pressable(lv_obj_t *o, lv_event_cb_t cb, void *ud)
{
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    ui_press_add(o);
    if (cb) lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, ud);
}

static lv_image_dsc_t dsc_for(uint16_t *px, int n)
{
    return (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = n, .h = n, .stride = n * 2 },
        .data_size = n * n * 2, .data = (const uint8_t *)px };
}

// ------------------------------------------------------------------ the panel
// Four pages (owner, 11 Dec 8:08, mockup v4): Now playing, Controls, Speakers, Recent.
// Every label is one line that scrolls round when it's long: nothing wraps or overlaps.
static lv_obj_t *s_panel, *s_strip, *s_page[PAGES], *s_dots;
static int s_cur = PG_NOW;
static float s_off = -PAGE_W * PG_NOW;   // the strip's x, px

// Now playing
static lv_obj_t *s_chip, *s_chip_l, *s_chip_n, *s_art, *s_art_ph, *s_title, *s_sub, *s_note, *s_title_sh, *s_sub_sh;
// the volume ring on Now playing (music_logic.h), the Speakers sheet (the room chip's), the side buttons' pill
static uint8_t s_ring_fade = 255;   // the ring over the strip: whole on Now playing and Controls, gone by Speakers
static lv_obj_t *s_ring, *s_pick, *s_btn_pill, *s_btn_pill_l;
static int s_ring_pos = -1, s_ring_w = RING_W;   // travel 0..100 shown; the track's width
static bool s_ring_knob, s_ring_held;           // the knob shows; a finger is on the ring
static void ring_build(lv_obj_t *pg);
static void vg_show(int v, bool held);
static void vg_hide(void);
static void vg_drop(void);
static void ring_sync(void);
static void pick_show(bool on);
static bool pick_open(void);
static lv_obj_t *s_np_prev, *s_np_play, *s_np_play_l, *s_np_next;   // the transport under the title (proposed-17)
// Controls
static lv_obj_t *s_ctl_room, *s_shuf, *s_play, *s_play_l, *s_prev, *s_next, *s_rep, *s_rep_one;
// the Volume panel (over Controls)
static lv_obj_t *s_vp, *s_vp_list, *s_vp_title, *s_vp_fade;
static float s_vp_x = PAGE_W;            // its x: PAGE_W = away to the right (a finger dragging it off)
EXT_RAM_BSS_ATTR static float s_vp_y;    // its pull down (0 = in place, 466 = gone): PSRAM, internal RAM stays flat
static bool s_vp_folding;                // folding into, or out of, Controls' volume pill
static uint32_t s_fold_col;
static lv_color_t s_fold_bg;   // the Volume panel's own fill (black, or the flat colour when PSRAM is short): put back after a fold
// a fill-style pill slider (iOS redesign): the track, a white fill from the left that is also the
// clip for the dark copy of the label, and the percent (white over the track, dark over the fill)
typedef struct { lv_obj_t *pill, *fill, *pct, *pct_d; bool pct_always; char room[40]; int vol; } slider_t;   // room "" = all speakers; vol: the real %
static slider_t s_sl[MAX_MEMBERS + 1];
static slider_t s_vsl;   // Controls' volume (the group)
static int s_nsl;
static struct { char id[16]; uint32_t key; uint16_t *px; lv_image_dsc_t dsc; } s_artpic, s_thumb[THUMB_SLOTS];
// Recent and Speakers
static lv_obj_t *s_rec_list, *s_rec_sub, *s_spk_list;
static lv_obj_t *s_rec_img[MAX_REC];
static char s_rec_img_id[MAX_REC][16];
static char s_rec_ids[MAX_REC][12];
static char s_room_names[MAX_ROOMS][40];

// one line, at most w wide, scrolling round when longer (never wraps)
static lv_obj_t *one_line(lv_obj_t *l, int w)
{
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(l, w);
    return l;
}

// Text over the gradient gets the soft shadow Now playing's title has (owner, 13 Dec: "add that
// glow to all text and titles over a gradient"): a black copy at SHADOW_OPA, with the real label
// as its child 1 px up, so the pair lays out (flex, align) as one object. glow_label returns the
// pair (position it); glow_set / glow_line set both, in the same tick, so marquees stay in step.
static lv_obj_t *glow_label(lv_obj_t *par, const lv_font_t *f, uint32_t col, const char *t)
{
    lv_obj_t *back = label(par, f, 0x000000, t);
    lv_obj_set_style_text_opa(back, SHADOW_OPA, 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_t *front = label(back, f, col, t);
    // text_opa is inherited: without this the front took the shadow's 35% and white read grey
    // (owner, 19 Dec 7:53-7:54 AM: "Speakers", "Tap to add or remove", "Recent" should be white)
    lv_obj_set_style_text_opa(front, LV_OPA_COVER, 0);
    lv_obj_set_pos(front, 0, -1);
    return back;
}
static lv_obj_t *glow_front(lv_obj_t *back) { return lv_obj_get_child(back, 0); }
static void glow_set(lv_obj_t *back, const char *t) { set_text(back, t); set_text(glow_front(back), t); }
static lv_obj_t *glow_line(lv_obj_t *back, int w, lv_text_align_t a)
{
    one_line(back, w);
    one_line(glow_front(back), w);
    lv_obj_set_style_text_align(back, a, 0);
    lv_obj_set_style_text_align(glow_front(back), a, 0);
    return back;
}

static void dots_show(void) { ui_dots_set(s_dots, s_cur); }   // the page you're on: long, solid (ui_pager)

static bool s_finger_down; // a touch is on the Music panel (drag_tick)
static bool music_moving(void)   // a finger on it, or a page or the Volume panel still sliding
{
    return s_finger_down || gp_spring_running(&s_off) || gp_spring_running(&s_vp_x) || gp_spring_running(&s_vp_y) || s_vp_folding;
}
static bool s_bg_have;     // the gradient has the cover's colours

// The backdrop is three soft glows of the Now playing cover's own colours (220 px, not dimmed) on a
// dark base: top-left to top-right across the panel, and the bottom colour rising over it, each at
// 65% brightness so white text reads (owner, 11 Dec 12:59: the cheap gradient; mockup option B).
// LVGL's own gradients banded in RGB565 ("too blocky", 1:07), and a see-through glow over the whole
// screen cost every swiped frame a full blend (15 fps, 1:17). So it's opaque bands of small
// dithered tiles (music_band_tile), unscaled: every frame a plain copy, nothing hidden while
// moving. Since 13 Dec the bands live in the shared library ui_backdrop (the chat uses it too,
// owner 13 Dec): the same tiles and geometry, see ui_backdrop.h. ~138 KB in 4-7 KB pieces while
// Music is open, freed when it closes. No cover: a quiet default.
#define BACK_PCT   65    // the colours' brightness
#define BACK_DEF_TL  0x2C3448   // with no cover
#define BACK_DEF_TR  0x3A2C44
#define BACK_DEF_BOT 0x1E3A44
static ui_backdrop_t s_bd;        // one set of bands,
static lv_obj_t *s_bd_box[2];     // seen [0] behind the pages and [1] behind the Volume panel
static void glow_init(lv_obj_t *par, int w)   // the backdrop's view, made once with the panel
{
    s_bd_box[w] = ui_backdrop_create(&s_bd, par, PAGE_W);
}
#define BANDS_FLOOR (300 * 1024)   // PSRAM left free after the bands, or a flat colour instead
static void bands_free(void)   // Music closing: Pals needs the room
{
    for (int w = 0; w < 2; w++) if (s_bd_box[w]) hide(s_bd_box[w], true);
    ui_backdrop_free(&s_bd);
}
static void backdrop_tint(const uint16_t *px, int n)   // the cover's colours, or NULL: a quiet default
{
    bool fresh = !ui_backdrop_ready(&s_bd);
    size_t all = ui_backdrop_bytes(PAGE_W);
    bool art = px && n >= 4;   // no cover yet: slate and plum, never plain black (owner, 1:11)
    uint32_t tl = art ? music_region_avg(px, n, 0, n / 2, 0, n / 2, BACK_PCT) : BACK_DEF_TL;
    uint32_t tr = art ? music_region_avg(px, n, n / 2, n, 0, n / 2, BACK_PCT) : BACK_DEF_TR;
    uint32_t bot = art ? music_region_avg(px, n, 0, n, n / 2, n, BACK_PCT) : BACK_DEF_BOT;
    s_fold_col = bot;   // the Volume panel's colour while it folds
    // short of PSRAM: one flat colour from the cover instead of the bands (owner's card, 13 Dec)
    size_t free_now = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (fresh && !music_bands_fit(free_now, all, BANDS_FLOOR)) {
        uint32_t c = music_mix3(tl, tr, bot);
        ESP_LOGW(TAG, "backdrop: flat colour, PSRAM free %u KB (the bands need %u KB + %u KB spare)",
                 (unsigned)(free_now / 1024), (unsigned)(all / 1024), (unsigned)(BANDS_FLOOR / 1024));
        lv_obj_t *under[] = { s_panel, s_vp };
        for (int i = 0; i < 2; i++) {
            if (!under[i]) continue;
            lv_obj_set_style_bg_color(under[i], lv_color_hex(c), 0);
            lv_obj_set_style_bg_opa(under[i], LV_OPA_COVER, 0);
        }
        return;
    }
    if (!ui_backdrop_set(&s_bd, tl, tr, bot, 0)) {   // only what's missing is allocated
        ESP_LOGW(TAG, "backdrop: no room for the bands");
        bands_free();
        return;   // the panel's own black
    }
    if (fresh) ESP_LOGI(TAG, "backdrop: %d bands, %u KB; PSRAM free %u KB, largest %u KB", UI_BD_NBANDS, (unsigned)(all / 1024),
                        (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                        (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    for (int w = 0; w < 2; w++) if (s_bd_box[w]) hide(s_bd_box[w], false);
}

static void strip_apply(void *o, int32_t v)
{
    (void)o;
    s_off = v;
    lv_obj_set_style_translate_x(s_strip, v, 0);
    // the ring sits over the strip (one ring for Now playing and Controls): it fades out as Speakers comes in
    int fade = v >= -PAGE_W ? 255 : v <= -2 * PAGE_W ? 0 : (int)((v + 2 * PAGE_W) * 255 / PAGE_W);
    if (fade != s_ring_fade) {
        s_ring_fade = (uint8_t)fade;
        if (s_ring) lv_obj_invalidate(s_ring);
    }
}
static const char *PAGE_NAME[PAGES] = { "Now playing", "Controls", "Recent" };
static void go_page(int page, float v)
{
    if (page < 0) page = 0;
    if (page >= PAGES) page = PAGES - 1;
    if (page != s_cur) ESP_LOGI(TAG, "page %s", PAGE_NAME[page]);
    s_cur = page;
    dots_show();
    ui_carousel_settle(&s_off, strip_apply, NULL, s_off, page, PAGE_W, v);   // the shared carousel (ui_carousel)
    if (page == PG_RECENT) post_job(J_RECENTS, NULL, NULL);
}

// "Bedroom", or "Bedroom + 2" when grouped
// The chip's room name: NP_CHIP_MAX_W less the pads (12 + 14), the icon (20), the chevron (16) and three gaps (7)
#define CHIP_NAME_W  (NP_CHIP_MAX_W - 26 - 20 - 16 - 3 * 7)
#define CHIP_PLUS_W  48   // "+ 12" in Inter 17, and the gap before it
// The room chip: the room's name (cut with "..." past CHIP_NAME_W) and, grouped, "+ N" that always shows whole
static void chip_room(const char *room, int nmem)
{
    char n[16] = "";
    if (nmem > 1) snprintf(n, sizeof(n), "+ %d", nmem - 1);
    set_text(s_chip_l, room && *room ? room : "Speakers");
    set_text(s_chip_n, n);
    hide(s_chip_n, !*n);
    lv_obj_set_style_max_width(s_chip_l, *n ? CHIP_NAME_W - CHIP_PLUS_W : CHIP_NAME_W, 0);
}

static void group_label(char *out, size_t n)
{
    const mnow_t *w = &s_d->now;
    if (w->nmem > 1) snprintf(out, n, "%s + %d", w->room, w->nmem - 1);
    else snprintf(out, n, "%s", *w->room ? w->room : "Speakers");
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
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    ui_press_add_halo(b);   // the squish and a light circle: a touch you can see (owner, 13 Dec)
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    if (lbl) *lbl = l;
    return b;
}

// the transport: on Now playing and on Controls
static void play_cb(lv_event_t *e)
{
    if (s_swiped) return;
    (void)e;
    bool playing = !strncmp(s_d->now.state, "playing", sizeof(s_d->now.state));   // bounded: a clean regen builds (18 Dec)
    snprintf(s_d->now.state, sizeof(s_d->now.state), "%s", playing ? "paused" : "playing");   // at once; the bridge confirms
    s_d->fresh_now = true;
    post_job(J_ACT, "toggle", NULL);
}
static void next_cb(lv_event_t *e) { (void)e; if (!s_swiped) post_job(J_ACT, "next", NULL); }
static void prev_cb(lv_event_t *e) { (void)e; if (!s_swiped) post_job(J_ACT, "prev", NULL); }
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
    const char *nx = music_repeat_next(s_d->now.repeat);
    snprintf(s_d->now.repeat, sizeof(s_d->now.repeat), "%s", nx);
    s_d->fresh_now = true;
    post_job(J_ACT, "repeat", nx);
}

// ---- 1. Now playing (iOS redesign, proposed-17, 12 Dec): the speaker chip (above the cover since
// 27 Dec), a 140 px cover, the title, artist · album, and previous / play / next under them
static void chip_cb(lv_event_t *e) { (void)e; if (!s_swiped) pick_show(true); }   // the Speakers sheet
#define MAT_OPA 41   // "material": white at 16% over the backdrop (no blur, ever)

// Left by hand (a pull down, owner 20 Dec 12:35 PM: the Home page went, the pull down is the way home): the pal is
// home till new music plays, the snooze (it was the Home page's tap, 16 Dec)
void music_left_by_hand(void)
{
    if (!s_d) return;
    char w[sizeof(s_snz.what)];
    snooze_what(w, sizeof(w));
    music_snooze_start(&s_snz, playing_now(), w);
    s_as_home = false;
    ESP_LOGI(TAG, "pulled down: back to the pal (Music keeps playing)");
}

static void build_now(lv_obj_t *pg)
{
    s_chip = box(pg, LV_SIZE_CONTENT, NP_CHIP_H, LV_RADIUS_CIRCLE, 0xFFFFFF);   // a light translucent capsule
    lv_obj_set_style_bg_opa(s_chip, MAT_OPA, 0);
    lv_obj_set_style_pad_left(s_chip, 12, 0);
    lv_obj_set_style_pad_right(s_chip, 14, 0);
    lv_obj_set_flex_flow(s_chip, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_chip, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_chip, 7, 0);
    label(s_chip, &lv_font_montserrat_20, 0xFFFFFF, LV_SYMBOL_VOLUME_MAX);
    s_chip_l = label(s_chip, &inter_semibold_17, 0xFFFFFF, "Speakers");   // the room: cut with "..." when long
    lv_label_set_long_mode(s_chip_l, LV_LABEL_LONG_DOT);
    lv_obj_set_height(s_chip_l, lv_font_get_line_height(&inter_semibold_17));   // one line: dots never wrap
    lv_obj_set_style_max_width(s_chip_l, CHIP_NAME_W, 0);
    s_chip_n = label(s_chip, &inter_semibold_17, 0xFFFFFF, "");   // "+ 5": always whole
    hide(s_chip_n, true);
    label(s_chip, &lv_font_montserrat_16, 0xFFFFFF, LV_SYMBOL_DOWN);   // it opens the Speakers sheet
    lv_obj_set_style_max_width(s_chip, NP_CHIP_MAX_W, 0);
    at(s_chip, 233, NP_CHIP_Y);   // above the cover, clear of the ring and of play / pause (27 Dec)
    lv_obj_set_ext_click_area(s_chip, 8);
    pressable(s_chip, chip_cb, NULL);

    s_art_ph = box(pg, ART_N, ART_N, 24, COL_ROW);   // until the picture comes
    at(s_art_ph, 233, NP_ART_Y);
    lv_obj_t *note = label(s_art_ph, &montserrat_48_cut, 0x5A5A5E, LV_SYMBOL_AUDIO);
    lv_obj_center(note);
    s_art = lv_image_create(pg);
    lv_obj_set_size(s_art, ART_N, ART_N);
    // An image rounds its own corners from the radius alone. clip_corner is for children: on a
    // childless image it only added two empty see-through layers per strip (perf/30fps, 13 Dec).
    lv_obj_set_style_radius(s_art, 24, 0);
    lv_obj_remove_flag(s_art, LV_OBJ_FLAG_CLICKABLE);
    at(s_art, 233, NP_ART_Y);
    hide(s_art, true);

    // title and artist · album with a faint soft shadow (owner, 11 Dec 12:28; kept, 13 Dec): a
    // black copy at ~35%, 1 px down, behind each. Both copies get their text in the same tick,
    // so their marquees scroll together.
    s_title_sh = one_line(label(pg, &inter_semibold_26, 0x000000, ""), 334);
    s_title = one_line(label(pg, &inter_semibold_26, 0xFFFFFF, ""), 334);
    s_sub_sh = one_line(label(pg, &inter_regular_22, 0x000000, ""), 306);
    s_sub = one_line(label(pg, &inter_regular_22, 0xFFFFFF, ""), 306);
    lv_obj_t *t4[] = { s_title_sh, s_title, s_sub_sh, s_sub };
    for (int i = 0; i < 4; i++) {
        lv_obj_set_style_text_align(t4[i], LV_TEXT_ALIGN_CENTER, 0);
        at(t4[i], 233, (i < 2 ? NP_TITLE_Y : NP_SUB_Y) + (i % 2 ? 0 : 1));   // the shadow: 1 px lower
    }
    lv_obj_set_style_text_opa(s_title_sh, SHADOW_OPA, 0);
    lv_obj_set_style_text_opa(s_sub_sh, SHADOW_OPA, 0);
    // artist line full white (owner, 19 Dec 7:54 AM: all of Music's text white; was 72%)

    s_note = one_line(label(pg, &inter_semibold_17, 0xFFFFFF, ""), 320);   // "No Sonos speakers found"
    lv_obj_set_style_text_align(s_note, LV_TEXT_ALIGN_CENTER, 0);
    at(s_note, 233, NP_TITLE_Y);
    hide(s_note, true);

    // the transport, so the most common action needs no swipe: 44 px glyphs, a 76 px white play
    s_np_prev = round_btn(pg, 233 - NP_SIDE_DX, NP_CTRL_Y, NP_SIDE_D, 0, LV_SYMBOL_PREV, &montserrat_36_cut, 0xFFFFFF, prev_cb, NULL);
    s_np_play = round_btn(pg, 233, NP_CTRL_Y, NP_PLAY_D, 0xFFFFFF, LV_SYMBOL_PLAY, &montserrat_36_cut, 0x000000, play_cb, &s_np_play_l);
    s_np_next = round_btn(pg, 233 + NP_SIDE_DX, NP_CTRL_Y, NP_SIDE_D, 0, LV_SYMBOL_NEXT, &montserrat_36_cut, 0xFFFFFF, next_cb, NULL);
    ring_build(pg);   // the volume around the glass, over everything on the page
}

static void now_fill(void)
{
    const mnow_t *n = &s_d->now;
    bool none = !n->ok;
    hide(s_note, !none);
    hide(s_title, none);
    hide(s_sub, none);
    hide(s_title_sh, none);
    hide(s_sub_sh, none);
    if (none) set_text(s_note, *n->error ? n->error : "Looking for your speakers...");
    chip_room(s_d->now.room, s_d->now.nmem);
    const char *title = *n->title ? n->title : (*n->container ? n->container : "Not playing");
    char sub[140];
    if (*n->artist && *n->container) snprintf(sub, sizeof(sub), "%s · %s", n->artist, n->container);
    else snprintf(sub, sizeof(sub), "%s", *n->artist ? n->artist : n->container);
    bool playing = !strcmp(n->state, "playing");
    if (s_pend.on) {   // a Recent you just tapped: its name and "Starting…" till the speakers answer
        hide(s_note, true);
        hide(s_title, false); hide(s_sub, false); hide(s_title_sh, false); hide(s_sub_sh, false);
        title = s_pend.title;
        snprintf(sub, sizeof(sub), "Starting…");
        playing = true;
    }
    set_text(s_title_sh, title);
    set_text(s_title, title);
    set_text(s_sub_sh, sub);
    set_text(s_sub, sub);
    set_text(s_np_play_l, playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    ring_sync();
}

// ---- 2. Controls: shuffle + repeat, previous / play / next, the volume row
// A fill-style pill slider (iOS redesign, owner 13 Dec): a translucent white track, a solid white
// fill from the left (flat right edge, the pill's corners clip it), the label drawn white over the
// track and dark (#111) where the fill passes under it. The dark copy lives inside the fill, which
// clips it to the fill's width: no blending per frame, nothing scaled.
#define PILL_DARK 0x111111
#define PCT_W 70
static void pill_text(lv_obj_t *par, const slider_t *s, int w, bool icon, const lv_font_t *f, const char *name,
                      uint32_t col, lv_obj_t **pct)
{
    int x = 20;
    if (icon) {   // the speaker glyph
        lv_obj_t *i = label(par, &lv_font_montserrat_22, col, LV_SYMBOL_VOLUME_MAX);
        lv_obj_align(i, LV_ALIGN_LEFT_MID, x, 0);
        x += 34;
    }
    if (name) {
        // one line; both copies get their text in the same tick, so a long name's marquees match
        lv_obj_t *t = one_line(label(par, f, col, name), w - x - PCT_W - 20);
        lv_obj_align(t, LV_ALIGN_LEFT_MID, x, 0);
    }
    *pct = label(par, &inter_semibold_20, col, "");
    lv_obj_set_width(*pct, PCT_W);
    lv_obj_set_style_text_align(*pct, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(*pct, LV_ALIGN_LEFT_MID, w - 20 - PCT_W, 0);   // from the left: the same place in the fill
    hide(*pct, !s->pct_always);
}
static void pill_make(slider_t *s, lv_obj_t *par, int w, int h, lv_opa_t track, bool icon, const lv_font_t *f,
                      const char *name, bool pct_always)
{
    s->pct_always = pct_always;
    s->pill = box(par, w, h, LV_RADIUS_CIRCLE, 0xFFFFFF);
    lv_obj_set_style_bg_opa(s->pill, track, 0);
    lv_obj_set_style_clip_corner(s->pill, true, 0);
    lv_obj_set_style_outline_color(s->pill, lv_color_hex(0xFFFFFF), 0);   // held: a soft ring
    lv_obj_set_style_outline_opa(s->pill, 140, 0);
    lv_obj_set_style_outline_width(s->pill, 0, 0);
    pill_text(s->pill, s, w, icon, f, name, 0xFFFFFF, &s->pct);   // over the track
    s->fill = box(s->pill, 0, h, 0, 0xFFFFFF);                    // the fill, and the dark copy's clip
    lv_obj_set_pos(s->fill, 0, 0);
    pill_text(s->fill, s, w, icon, f, name, PILL_DARK, &s->pct_d);
}
// a slider's travel: one speaker's own limit, or the group's
static int slider_cap(const slider_t *s) { return *s->room ? sp_room_cap(s->room) : VOL_CAP; }
static void pill_show(slider_t *s, int v)   // v: the real volume 0..100; the fill is at its place on the curve
{
    v = v < 0 ? 0 : v > 100 ? 100 : v;
    s->vol = v;
    lv_obj_set_width(s->fill, lv_obj_get_style_width(s->pill, 0) * music_vol_to_pos_cap(v, slider_cap(s)) / 100);   // full past the cap
    char b[8];
    snprintf(b, sizeof(b), "%d%%", v);
    set_text(s->pct, b);
    set_text(s->pct_d, b);
}
static int pill_now(const slider_t *s)   // the volume a slider shows, 0..100 (the real %, not its place)
{
    return s->vol;
}
static void pill_held(slider_t *s, bool on)   // a finger on it: the ring, and the percent
{
    lv_obj_set_style_outline_width(s->pill, on ? 3 : 0, 0);
    hide(s->pct, !on && !s->pct_always);
    hide(s->pct_d, !on && !s->pct_always);
}

// ---- 2. Controls (iOS redesign, proposed-20): the group, shuffle and repeat as 60 px round
// buttons (white when on, translucent when off), previous / play / next, a 56 px fill-style volume
static void shuf_rep_show(lv_obj_t *b, bool on)
{
    lv_obj_set_style_bg_opa(b, on ? LV_OPA_COVER : MAT_OPA, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(b, 0), lv_color_hex(on ? 0x000000 : 0xFFFFFF), 0);
}
static void build_ctrl(lv_obj_t *pg)
{
    // centred inside the volume ring (it's the volume here too: no volume row), every piece NP_RING_CLEAR px inside it
    s_ctl_room = glow_line(glow_label(pg, &inter_semibold_22, 0xFFFFFF, ""), CT_ROOM_W, LV_TEXT_ALIGN_CENTER);   // "Office +4"
    at(s_ctl_room, 233, CT_ROOM_Y);

    s_shuf = round_btn(pg, 233 - CT_SR_DX, CT_SR_Y, CT_SR_D, 0xFFFFFF, LV_SYMBOL_SHUFFLE, &lv_font_montserrat_28, 0x000000, shuf_cb, NULL);
    s_rep = round_btn(pg, 233 + CT_SR_DX, CT_SR_Y, CT_SR_D, 0xFFFFFF, LV_SYMBOL_LOOP, &lv_font_montserrat_28, 0x000000, rep_cb, NULL);
    s_rep_one = box(s_rep, 20, 20, LV_RADIUS_CIRCLE, 0x1C1C1E);   // repeat one: a small "1"
    lv_obj_add_flag(s_rep_one, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_align(s_rep_one, LV_ALIGN_TOP_RIGHT, 2, -2);
    lv_obj_t *one = label(s_rep_one, &inter_semibold_15, 0xFFFFFF, "1");
    lv_obj_center(one);

    s_prev = round_btn(pg, 233 - CT_SIDE_DX, CT_TRANSPORT_Y, CT_SIDE_D, 0, LV_SYMBOL_PREV, &montserrat_48_cut, 0xFFFFFF, prev_cb, NULL);
    s_play = round_btn(pg, 233, CT_TRANSPORT_Y, CT_PLAY_D, 0xFFFFFF, LV_SYMBOL_PLAY, &montserrat_48_cut, 0x000000, play_cb, &s_play_l);
    s_next = round_btn(pg, 233 + CT_SIDE_DX, CT_TRANSPORT_Y, CT_SIDE_D, 0, LV_SYMBOL_NEXT, &montserrat_48_cut, 0xFFFFFF, next_cb, NULL);
}

static void ctrl_fill(void)
{
    const mnow_t *n = &s_d->now;
    char g[64];
    group_label(g, sizeof(g));
    glow_set(s_ctl_room, g);
    set_text(s_play_l, !strcmp(n->state, "playing") ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    shuf_rep_show(s_shuf, n->shuffle);   // no dot under it any more: the fill says on
    shuf_rep_show(s_rep, !strcmp(n->repeat, "all") || !strcmp(n->repeat, "one"));
    hide(s_rep_one, strcmp(n->repeat, "one") != 0);
}

// ---- 3. the Volume panel: all speakers together, then each one
static void vp_apply(void *o, int32_t v)
{
    (void)o;
    s_vp_x = v;
    lv_obj_set_style_translate_x(s_vp, v, 0);
    if (v >= PAGE_W) hide(s_vp, true);
}
static bool vp_open(void) { return s_vp && !lv_obj_has_flag(s_vp, LV_OBJ_FLAG_HIDDEN); }
static void vp_fill(void);

// Opening and closing fold the panel out of, and back into, Controls' volume pill (owner, 13 Dec:
// "it should show a collapsing motion and bring me back to the playback controls screen"):
// ~250 ms ease-out on the one opaque container's own x, y, size and corner (no transform scale,
// no layer), its list and title fading first, then the panel. It's hidden, not deleted, and is
// over Controls the whole time, so closing always lands on Controls.
#define VP_FOLD_MS 250
// Controls' volume pill (build_ctrl: 346 x 56 centred at 233, 324), in panel coordinates: a constant,
// so folding needs no layout pass
#define VOL_PILL_X1 (233 - 346 / 2)
#define VOL_PILL_Y1 (324 - 56 / 2)
static const lv_area_t s_fold_pill = { VOL_PILL_X1, VOL_PILL_Y1, VOL_PILL_X1 + 345, VOL_PILL_Y1 + 55 };
static lv_area_t s_fold_from;   // the panel's rect at the start
static bool s_fold_close, s_fold_bands = true;
static bool s_band_was;   // the Volume panel's backdrop view was showing (a flat fallback hides it; ui_backdrop: one object)
static void vp_bands(bool on)
{
    if (on == s_fold_bands) return;
    s_fold_bands = on;
    if (s_bd_box[1]) hide(s_bd_box[1], !(on && s_band_was));
}
static void vp_restore(bool open)   // full size again; open: at x 0 with its list, closed: hidden off to the right
{
    vp_bands(true);
    lv_obj_set_pos(s_vp, 0, 0);
    lv_obj_set_size(s_vp, PAGE_W, 466);
    lv_obj_set_style_radius(s_vp, 0, 0);
    lv_obj_set_style_bg_color(s_vp, s_fold_bg, 0);
    lv_obj_set_style_opa(s_vp, LV_OPA_COVER, 0);
    lv_obj_t *kids[] = { s_vp_list, s_vp_title, s_vp_fade };
    for (int i = 0; i < 3; i++) hide(kids[i], false);
    s_vp_x = open ? 0 : PAGE_W;
    lv_obj_set_style_translate_x(s_vp, (int32_t)s_vp_x, 0);
    s_vp_y = 0;   // a pull down's offset gone too
    lv_obj_set_style_translate_y(s_vp, 0, 0);
    hide(s_vp, !open);
}
static void vp_fold_frame(void *o, int32_t v)   // v: 0 = the full panel .. 1000 = the pill
{
    (void)o;
    const lv_area_t *a = &s_fold_from, *b = &s_fold_pill;
    lv_obj_set_pos(s_vp, music_lerp(a->x1, b->x1, v), music_lerp(a->y1, b->y1, v));
    lv_obj_set_size(s_vp, music_lerp(lv_area_get_width(a), lv_area_get_width(b), v),
                    music_lerp(lv_area_get_height(a), lv_area_get_height(b), v));
    lv_obj_set_style_radius(s_vp, music_lerp(0, lv_area_get_height(b) / 2, v), 0);
    bool bands;
    int po;
    music_vp_fold(v, &bands, &po);
    vp_bands(bands);   // the backdrop while it's big, then a plain rounded rect (its corners show)
    lv_obj_set_style_opa(s_vp, po, 0);   // only on the small plain rect: cheap
}
static void vp_fold_done(lv_anim_t *a)
{
    (void)a;
    s_vp_folding = false;
    vp_restore(!s_fold_close);
}
static void vp_fold(bool close)
{
    lv_anim_delete(&s_vp_folding, vp_fold_frame);
    gp_spring_stop(&s_vp_x);
    gp_spring_stop(&s_vp_y);
    lv_obj_set_style_translate_y(s_vp, 0, 0);
    s_vp_y = 0;
    if (!s_vp_folding) s_fold_bg = lv_obj_get_style_bg_color(s_vp, 0);
    if (s_fold_bands)
        s_band_was = s_bd_box[1] && !lv_obj_has_flag(s_bd_box[1], LV_OBJ_FLAG_HIDDEN);
    int x0 = close ? (int)s_vp_x : 0;   // closing from a drag: from where the finger left it
    s_fold_from = (lv_area_t){ x0, 0, x0 + PAGE_W - 1, 465 };
    s_fold_close = close;
    s_vp_folding = true;
    // the list, title and fade go at once (13 Dec: fading them blended the whole list every frame,
    // 38 ms frames); no corner clipping of its children (a masked full-screen redraw)
    lv_obj_t *kids[] = { s_vp_list, s_vp_title, s_vp_fade };
    for (int i = 0; i < 3; i++) hide(kids[i], true);
    lv_obj_set_style_bg_color(s_vp, lv_color_hex(s_fold_col), 0);
    lv_obj_set_style_translate_x(s_vp, 0, 0);
    hide(s_vp, false);
    vp_fold_frame(NULL, close ? 0 : 1000);
    lv_anim_t an;
    lv_anim_init(&an);
    lv_anim_set_var(&an, &s_vp_folding);
    lv_anim_set_exec_cb(&an, vp_fold_frame);
    lv_anim_set_values(&an, close ? 0 : 1000, close ? 1000 : 0);
    lv_anim_set_duration(&an, VP_FOLD_MS);
    lv_anim_set_path_cb(&an, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&an, vp_fold_done);
    lv_anim_start(&an);
}
static void vp_hide_now(void)   // no motion (the screen dims, Music closes): just gone
{
    lv_anim_delete(&s_vp_folding, vp_fold_frame);
    s_vp_folding = false;
    gp_spring_stop(&s_vp_x);
    gp_spring_stop(&s_vp_y);
    vp_open_flag = false;
    vp_restore(false);
}
// The pull down (27 Dec: a swipe down on the volume screen goes back to the player):
// the panel follows the finger down 1:1, and on letting go past half the screen or on a flick (ui_drag_past_half,
// as every app's pull down) it slides away with the finger's speed onto Now playing; short of that it springs back.
// Only the panel moves: no volume is sent, no speaker asked.
static void vp_apply_y(void *o, int32_t v)
{
    (void)o;
    s_vp_y = v;
    lv_obj_set_style_translate_y(s_vp, v, 0);
}
static void vp_pulled_away(void *o)
{
    (void)o;
    s_vp_folding = false;
    vp_open_flag = false;
    vp_restore(false);
}
static void vp_pull_end(int dy, float v)
{
    bool gone = ui_drag_past_half((float)(dy > 0 ? dy : 0), v, 466);
    use_log("volume panel pull: %d px, %.2f px/ms: %s", dy, (double)v, gone ? "Now playing" : "sprang back");
    if (!gone) {
        gp_spring(&s_vp_y, vp_apply_y, NULL, s_vp_y, 0, v, 0.40f, 0.90f);
        return;
    }
    s_vp_folding = true;   // no new touch takes it while it goes (drag_tick: let the fold finish)
    if (s_cur != PG_NOW) go_page(PG_NOW, 0);   // the main player under it as it slides away
    gp_spring(&s_vp_y, vp_apply_y, vp_pulled_away, s_vp_y, 466, v, 0.40f, 1.0f);
}
static void vp_show(bool open, float v)
{
    if (open && vp_open() && !s_vp_folding) {   // a drag that didn't go far enough: springs back
        gp_spring(&s_vp_x, vp_apply, NULL, s_vp_x, 0, v, 0.40f, 0.90f);
        return;
    }
    if (open) {
        ESP_LOGI(TAG, "volume panel");
        vp_fill();
        lv_obj_scroll_to_y(s_vp_list, 0, LV_ANIM_OFF);
        post_job(J_STATE, NULL, NULL);   // each speaker's own volume, now
    }
    vp_open_flag = open;
    vp_fold(!open);   // out of the pill, or back into it
}

// The Volume panel (iOS redesign, owner 13 Dec): "Volume" and a down chevron at the top (a tap
// closes it), then a 280 px column: "All speakers" (66 px pill), "ROOMS", and a 56 px pill per
// room, 12 px apart, scrolling up and down. The gutters beside the column never move a slider.
#define VP_COL_W 280
#define VP_LIST_Y 70
static void build_vp(lv_obj_t *panel)
{
    s_vp = box(panel, PAGE_W, 466, 0, 0x000000);
    lv_obj_set_pos(s_vp, 0, 0);
    lv_obj_add_flag(s_vp, LV_OBJ_FLAG_CLICKABLE);   // touches stop here, not on Controls under it
    glow_init(s_vp, 1);
    s_vp_list = lv_obj_create(s_vp);   // full width, so up/down in the gutters scrolls it too
    lv_obj_remove_style_all(s_vp_list);
    lv_obj_set_size(s_vp_list, PAGE_W, 466 - VP_LIST_Y);
    lv_obj_set_pos(s_vp_list, 0, VP_LIST_Y);
    lv_obj_add_flag(s_vp_list, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM);
    ui_meas_scroll(s_vp_list, "music volume scroll");   // tear meter (27 Dec)
    // follows the finger (owner, 17 Dec 4:37 PM: one library for every page): the rubber band past
    // its ends, and a short list stretches and springs back. Up and down here are always the list's
    // (music_vol_gesture: MG_VERTICAL); sideways stays the sliders' and the swipe that closes it.
    ui_page_follow(s_vp_list);
    lv_obj_set_scroll_dir(s_vp_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_vp_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(s_vp_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_vp_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(s_vp_list, 82 - VP_LIST_Y, 0);
    lv_obj_set_style_pad_bottom(s_vp_list, 90, 0);
    lv_obj_set_style_pad_row(s_vp_list, 12, 0);

    s_vp_title = lv_obj_create(s_vp);   // "Volume" ⌄: a tap on it closes the panel
    lv_obj_remove_style_all(s_vp_title);
    lv_obj_remove_flag(s_vp_title, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(s_vp_title, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_vp_title, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_vp_title, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_vp_title, 8, 0);
    glow_label(s_vp_title, &inter_semibold_24, 0xFFFFFF, "Volume");
    lv_obj_t *chev = glow_label(s_vp_title, &lv_font_montserrat_16, 0xFFFFFF, LV_SYMBOL_DOWN);
    lv_obj_align(s_vp_title, LV_ALIGN_TOP_MID, 0, 28);

    s_vp_fade = box(s_vp, PAGE_W, 64, 0, 0x000000);   // a soft dark fade: the list goes on below
    lv_obj_set_pos(s_vp_fade, 0, 466 - 64);
    lv_obj_set_style_bg_grad_color(s_vp_fade, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_grad_dir(s_vp_fade, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(s_vp_fade, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(s_vp_fade, 200, 0);

    s_vp_x = PAGE_W;
    lv_obj_set_style_translate_x(s_vp, PAGE_W, 0);
    hide(s_vp, true);
}

static void vp_row(const char *name, const char *room, int v, bool master)
{
    if (s_nsl > MAX_MEMBERS) return;
    slider_t *s = &s_sl[s_nsl++];
    snprintf(s->room, sizeof(s->room), "%s", room);
    // every row's % always shown, each speaker's own
    if (master) pill_make(s, s_vp_list, VP_COL_W, 66, 56, true, &inter_semibold_24, name, true);
    else pill_make(s, s_vp_list, VP_COL_W, 56, 56, false, &inter_semibold_22, name, true);
    pill_show(s, v);
}

static void vp_fill(void)
{
    lv_obj_clean(s_vp_list);
    s_nsl = 0;
    const mnow_t *n = &s_d->now;
    vp_row(n->nmem > 1 ? "All speakers" : (*n->room ? n->room : "Volume"), "", n->volume, true);
    if (n->nmem > 1) {
        lv_obj_t *rooms = glow_label(s_vp_list, &inter_semibold_15, 0xFFFFFF, "ROOMS");
        lv_obj_set_style_text_letter_space(rooms, 2, 0);
        lv_obj_set_style_text_letter_space(glow_front(rooms), 2, 0);
        lv_obj_set_width(rooms, VP_COL_W - 16);
        lv_obj_set_style_margin_top(rooms, 6, 0);
        for (int i = 0; i < n->nmem; i++) vp_row(n->mem[i].name, n->mem[i].name, n->mem[i].volume, false);
    }
}

static void vp_refresh(void)   // new numbers from the bridge, without rebuilding under a finger
{
    const mnow_t *n = &s_d->now;
    if (s_nsl != (n->nmem > 1 ? n->nmem + 1 : 1)) { vp_fill(); return; }
    for (int i = 0; i < s_nsl; i++) {
        int v = n->volume;
        if (*s_sl[i].room)
            for (int k = 0; k < n->nmem; k++) if (!strcmp(n->mem[k].name, s_sl[i].room)) v = n->mem[k].volume;
        pill_show(&s_sl[i], v);
    }
}

// a volume to the bridge: "" = the group (keeps each speaker's share), else one speaker
static void send_volume(const char *room, int v)
{
    v = *room ? sp_vol_clamp(v, sp_room_cap(room)) : sp_vol_clamp(v, s_vol_cap);   // the limit; sonos_direct and the bridge clamp again
    char b[8];
    snprintf(b, sizeof(b), "%d", v);
    if (*room) post_job(J_SVOL, b, room);
    else if (post_job(J_ACT, "vol", b)) s_vol_sent++;
}

// ---- the volume ring (music_logic.h): the group's volume around the round glass on Now playing, 270 degrees
// open at the bottom, its full sweep the group's limit (VOL_CAP: its loudest-allowed speaker's). A thin white
// track at 22%, the volume solid white. A drag along it moves the volume from where it was (no jump to the
// finger), with the big percent over the dimmed cover; a drag across it is a page swipe or the pull down as
// anywhere else. Drawn by hand (two arcs and a dot): no lv_arc widget, no transform, no blur; a move redraws
// only the stretch of the ring that changed.
#define RING_TRACK_OPA 56   // 22%
#define RING_KNOB      26
static void ring_no_hit(lv_event_t *e)   // the buttons and the cover under it keep their touches
{
    lv_hit_test_info_t *h = lv_event_get_param(e);
    h->res = false;
}
#ifdef CONFIG_PUFFS_MUSIC_BENCH
static bool s_bench_no_ring;     // the bench's second run: the ring left out while the strip moves (sizes its cost)
static bool s_bench_ring_live;   // its first run: the ring drawn live as before, never from the cache
#endif

// ---- The ring's cached picture (26 Dec). A swipe moves the strip, so every frame redraws the whole glass, and with
// it both arcs: LVGL measures an arc's edges (its radius and angle masks) and mixes it in over its whole 444 px box,
// row by row, ~200k pixels for ~9k of ring, twice (the track, then the volume). The bench: 22 fps with the ring,
// 27.4 fps without. So the two arcs are measured once, with LVGL's own masks, into a small picture: per row of the
// box at most two runs of pixels, each with the track's and the volume's coverage (two bytes a pixel, ~19 KB, PSRAM,
// plus a 7 KB row table). A full-width redraw mixes those runs into the strip with the same arithmetic LVGL uses
// (music_ring_mix: white over what's there, the track at RING_TRACK_OPA, the volume solid, both times the fade
// toward Speakers), so it's the live ring's pixels, without the box's empty middle. Only the resting look is
// cached: a finger on the ring (the knob, the thick track) and the side buttons' thick track draw live, as do a
// narrow redraw (cheap there) and any layer that isn't the screen's own. Made again when the volume moves: in
// music_tick once it has stood still RC_SETTLE_MS, or by the first frame of a swipe that finds it stale.
#define RC_RAD    (RING_R + RING_W / 2)   // the arcs' outer radius at rest (LVGL's radius)
#define RC_ROWS   (2 * RC_RAD)
#define RC_RUNS   2                       // left and right side of the glass (one across the top)
#define RC_GAP    6                       // clear pixels this short inside a run are kept in it
#define RC_SETTLE_MS 300
typedef struct { int16_t x, n; uint32_t at; } rc_run_t;   // a run: x in the box, length, where its coverage starts
static rc_run_t *s_rc_run;      // RC_ROWS x RC_RUNS, then two rows of scratch (PSRAM)
static uint8_t *s_rc_px;        // per run: n bytes of the track's coverage, then n of the volume's (PSRAM)
static size_t s_rc_cap;         // s_rc_px's size
static int s_rc_pos = -2;       // the travel it shows (-2: none made)
static int64_t s_rc_moved;      // when the ring last changed (µs): music_tick waits RC_SETTLE_MS after it
static bool s_rc_logged;        // its first make per opening reaches battery.log

typedef struct {   // one arc's masks, set up as lv_draw_sw_arc sets them up (LVGL 9.4)
    lv_draw_sw_mask_angle_param_t ang;
    lv_draw_sw_mask_radius_param_t out, in;
    bool in_ok;
    void *list[4];
    lv_opa_t *circle;   // the rounded ends' disc, width x width
    lv_area_t r1, r2;   // where the two ends' discs sit
    int w;
} rc_arc_t;

// lv_draw_sw_arc's get_rounded_area (static there): the box of the round end at angle
static void rc_round_area(int16_t angle, int32_t radius, uint8_t thickness, lv_area_t *res)
{
    int32_t th = thickness / 2;
    uint8_t corr = (thickness & 0x01) ? 0 : 1;
    int32_t cx = ((radius - th) * lv_trigo_cos(angle)) >> (LV_TRIGO_SHIFT - 8);
    int32_t cy = ((radius - th) * lv_trigo_sin(angle)) >> (LV_TRIGO_SHIFT - 8);
    if (cx > 0) { cx = (cx - 128) >> 8; res->x1 = cx - th + corr; res->x2 = cx + th; }
    else { cx = (cx + 128) >> 8; res->x1 = cx - th; res->x2 = cx + th - corr; }
    if (cy > 0) { cy = (cy - 128) >> 8; res->y1 = cy - th + corr; res->y2 = cy + th; }
    else { cy = (cy + 128) >> 8; res->y1 = cy - th; res->y2 = cy + th - corr; }
}

// lv_draw_sw_arc's add_circle (static there): a round end added into one row's mask
static void rc_add_circle(const lv_opa_t *circle, const lv_area_t *row, const lv_area_t *ca, lv_opa_t *m, int32_t w)
{
    lv_area_t c;
    if (!lv_area_intersect(&c, ca, row)) return;
    const lv_opa_t *s = circle + w * (c.y1 - ca->y1) + (c.x1 - ca->x1);
    lv_opa_t *d = m + c.x1 - row->x1;
    for (int32_t x = 0; x < lv_area_get_width(&c); x++) {
        uint32_t r = d[x] + s[x];
        d[x] = r > 255 ? 255 : r;
    }
}

// (its masks are set up even when it returns false: rc_arc_free after either way)
static bool rc_arc_init(rc_arc_t *a, int32_t cx, int32_t cy, int32_t radius, int32_t width, int32_t start, int32_t end)
{
    memset(a, 0, sizeof(*a));
    if (width > radius) width = radius;
    a->w = width;
    lv_area_t out = { cx - radius, cy - radius, cx + radius - 1, cy + radius - 1 };   // lv_draw_arc's box
    lv_area_t in = { out.x1 + width, out.y1 + width, out.x2 - width, out.y2 - width };
    while (start >= 360) start -= 360;
    while (end >= 360) end -= 360;
    lv_draw_sw_mask_angle_init(&a->ang, cx, cy, start, end);
    a->list[0] = &a->ang;
    lv_draw_sw_mask_radius_init(&a->out, &out, LV_RADIUS_CIRCLE, false);
    a->list[1] = &a->out;
    if (lv_area_get_width(&in) > 0 && lv_area_get_height(&in) > 0) {
        lv_draw_sw_mask_radius_init(&a->in, &in, LV_RADIUS_CIRCLE, true);
        a->list[2] = &a->in;
        a->in_ok = true;
    }
    a->circle = lv_malloc(width * width);
    if (!a->circle) return false;
    lv_memset(a->circle, 0xff, width * width);
    lv_area_t ca = { 0, 0, width - 1, width - 1 };
    lv_draw_sw_mask_radius_param_t cp;
    lv_draw_sw_mask_radius_init(&cp, &ca, width / 2, false);
    void *cl[2] = { &cp, NULL };
    for (int32_t h = 0; h < width; h++)
        if (lv_draw_sw_mask_apply(cl, a->circle + h * width, 0, h, width) == LV_DRAW_SW_MASK_RES_TRANSP)
            lv_memzero(a->circle + h * width, width);
    lv_draw_sw_mask_free_param(&cp);
    rc_round_area(start, radius, width, &a->r1);
    lv_area_move(&a->r1, cx, cy);
    rc_round_area(end, radius, width, &a->r2);
    lv_area_move(&a->r2, cx, cy);
    return true;
}

static void rc_arc_free(rc_arc_t *a)
{
    lv_draw_sw_mask_free_param(&a->ang);
    lv_draw_sw_mask_free_param(&a->out);
    if (a->in_ok) lv_draw_sw_mask_free_param(&a->in);
    lv_free(a->circle);
    a->circle = NULL;
}

// one row of one arc's coverage, as lv_draw_sw_arc makes it for a row as wide as its box; false: a row LVGL would
// fill without a mask (never in a row this wide: the middle is always clear)
static bool rc_arc_row(rc_arc_t *a, int32_t x1, int32_t y, int32_t n, lv_opa_t *m)
{
    lv_memset(m, 0xff, n);
    lv_draw_sw_mask_res_t res = lv_draw_sw_mask_apply(a->list, m, x1, y, n);
    if (res == LV_DRAW_SW_MASK_RES_FULL_COVER) return false;
    if (res == LV_DRAW_SW_MASK_RES_TRANSP) lv_memzero(m, n);
    lv_area_t row = { x1, y, x1 + n - 1, y };
    if (y >= a->r1.y1 && y <= a->r1.y2) rc_add_circle(a->circle, &row, &a->r1, m, a->w);
    if (y >= a->r2.y1 && y <= a->r2.y2) rc_add_circle(a->circle, &row, &a->r2, m, a->w);
    return true;
}

static void ring_cache_free(void)
{
    heap_caps_free(s_rc_run);
    heap_caps_free(s_rc_px);
    s_rc_run = NULL;
    s_rc_px = NULL;
    s_rc_cap = 0;
    s_rc_pos = -2;
}

static bool ring_cache_fresh(void) { return s_rc_px && s_rc_pos == s_ring_pos; }

// The ring at rest as it is now (s_ring_pos, RING_W), measured in the box's own coordinates (centre RC_RAD, RC_RAD:
// the masks only see where a pixel sits from the centre). Two passes: the runs and their size, then their coverage.
static bool ring_cache_build(void)
{
    if (s_ring_held || s_ring_knob || s_ring_w != RING_W || s_ring_pos < 0) return false;   // only the resting look
    int64_t t0 = esp_timer_get_time();
    s_rc_pos = -2;
    if (!s_rc_run) s_rc_run = heap_caps_malloc(RC_ROWS * RC_RUNS * sizeof(rc_run_t) + 2 * RC_ROWS, MALLOC_CAP_SPIRAM);
    if (!s_rc_run) return false;
    lv_opa_t *mt = (lv_opa_t *)(s_rc_run + RC_ROWS * RC_RUNS), *mv = mt + RC_ROWS;
    int px, py;
    int end = music_ring_point(s_ring_pos, &px, &py);
    bool vol = s_ring_pos > 0;   // as ring_draw_cb: the volume's arc only above 0
    rc_arc_t at, av = { 0 };
    bool ok = rc_arc_init(&at, RC_RAD, RC_RAD, RC_RAD, RING_W, RING_START, (RING_START + RING_SPAN / 10) % 360);
    bool okv = true;
    if (vol) okv = rc_arc_init(&av, RC_RAD, RC_RAD, RC_RAD, RING_W, RING_START, end == RING_START ? (end + 1) % 360 : end);
    size_t total = 0;
    for (int pass = 0; ok && okv && pass < 2; pass++) {
        if (pass == 1) {
            if (total > s_rc_cap) {
                heap_caps_free(s_rc_px);
                s_rc_px = heap_caps_malloc(total, MALLOC_CAP_SPIRAM);
                s_rc_cap = s_rc_px ? total : 0;
                if (!s_rc_px) { ok = false; break; }
            }
            total = 0;
        }
        for (int y = 0; ok && y < RC_ROWS; y++) {
            ok = rc_arc_row(&at, 0, y, RC_ROWS, mt);
            if (!ok) break;
            if (vol) ok = rc_arc_row(&av, 0, y, RC_ROWS, mv);
            else lv_memzero(mv, RC_ROWS);
            rc_run_t *r = s_rc_run + y * RC_RUNS;
            if (pass == 0) {   // the runs: what either arc touches, short gaps kept in
                int k = 0, x = 0;
                memset(r, 0, RC_RUNS * sizeof(rc_run_t));
                while (ok && x < RC_ROWS) {
                    if (!mt[x] && !mv[x]) { x++; continue; }
                    int x0 = x, last = x;
                    for (; x < RC_ROWS && x - last <= RC_GAP; x++) if (mt[x] || mv[x]) last = x;
                    if (k == RC_RUNS) { ok = false; break; }   // more than two: not the ring's shape
                    r[k].x = (int16_t)x0;
                    r[k].n = (int16_t)(last - x0 + 1);
                    r[k].at = (uint32_t)total;
                    total += 2 * (size_t)r[k].n;
                    k++;
                    x = last + 1;
                }
            } else {
                for (int k = 0; k < RC_RUNS; k++) {
                    if (!r[k].n) continue;
                    memcpy(s_rc_px + r[k].at, mt + r[k].x, r[k].n);
                    memcpy(s_rc_px + r[k].at + r[k].n, mv + r[k].x, r[k].n);
                }
            }
        }
    }
    rc_arc_free(&at);
    if (vol) rc_arc_free(&av);
    if (!ok || !okv) { ESP_LOGW(TAG, "ring cache: not made, drawn live"); return false; }
    s_rc_pos = s_ring_pos;
    int us = (int)(esp_timer_get_time() - t0);
    unsigned kb = (unsigned)((s_rc_cap + RC_ROWS * RC_RUNS * sizeof(rc_run_t) + 2 * RC_ROWS + 1023) / 1024);
    if (!s_rc_logged) use_log("ring cache: made in %d us, %u KB PSRAM", us, kb);
    else ESP_LOGD(TAG, "ring cache: made in %d us, %u KB", us, kb);
    s_rc_logged = true;
    return true;
}

// music_tick (display lock held): the cache made again once the ring has stood still, so a swipe finds it ready
static void ring_cache_warm(void)
{
    if (!s_ring || ring_cache_fresh() || s_ring_held || s_ring_knob || s_ring_w != RING_W || s_ring_pos < 0) return;
    if (esp_timer_get_time() - s_rc_moved < RC_SETTLE_MS * 1000LL) return;
    ring_cache_build();
}

// The ring from the cache, mixed straight into the screen's strip: true when it's drawn (or has nothing here)
static bool ring_cache_blit(lv_layer_t *layer, const lv_area_t *c)
{
    if (s_ring_held || s_ring_knob || s_ring_w != RING_W) return false;   // a finger on it: live, as it moves
#ifdef CONFIG_PUFFS_MUSIC_BENCH
    if (s_bench_ring_live) return false;
#endif
    if (layer->color_format != LV_COLOR_FORMAT_RGB565 || !layer->draw_buf || layer->opa < LV_OPA_MAX) return false;
    lv_area_t box = { c->x1 + RING_CX - RC_RAD, c->y1 + RING_CY - RC_RAD, c->x1 + RING_CX + RC_RAD - 1, c->y1 + RING_CY + RC_RAD - 1 };
    const lv_area_t *cl = &layer->_clip_area;
    if (cl->x1 > box.x1 || cl->x2 < box.x2) return false;   // narrower than the ring: live (LVGL's rows differ there)
    if (!ring_cache_fresh() && !music_moving()) return false;   // stale at rest: live (music_tick makes it)
    lv_area_t a;
    if (!lv_area_intersect(&a, &box, cl) || !lv_area_intersect(&a, &a, &layer->buf_area)) return true;   // none here
    if (!ui_layer_drain(layer, "music ring")) return false;   // the pages first (the draw thread idle); stuck: live
    if (!ring_cache_fresh() && !ring_cache_build()) return false;   // stale on a swipe's first frame: made now
    uint8_t ot = RING_TRACK_OPA * s_ring_fade / 255, ov = s_ring_pos > 0 ? s_ring_fade : 0;   // as the live arcs' opa
    uint32_t stride = layer->draw_buf->header.stride;
    for (int32_t y = a.y1; y <= a.y2; y++) {
        const rc_run_t *r = s_rc_run + (y - box.y1) * RC_RUNS;
        uint8_t *row = layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * stride;
        for (int k = 0; k < RC_RUNS; k++) {
            if (!r[k].n) continue;
            int32_t x = box.x1 + r[k].x;   // inside a (the clip spans the box)
            uint16_t *d = (uint16_t *)(row + (size_t)(x - layer->buf_area.x1) * 2);
            const uint8_t *t = s_rc_px + r[k].at;
            music_ring_mix(d, t, t + r[k].n, r[k].n, ot, ov);
        }
    }
    return true;
}

static void ring_draw_cb(lv_event_t *e)
{
    if (s_ring_pos < 0 || s_ring_fade == 0) return;
#ifdef CONFIG_PUFFS_MUSIC_BENCH
    if (s_bench_no_ring && gp_spring_running(&s_off)) return;
#endif
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(s_ring, &c);
    if (ring_cache_blit(layer, &c)) return;   // at rest, a full-width redraw (a swipe): the cached picture
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = c.x1 + RING_CX;
    d.center.y = c.y1 + RING_CY;
    d.width = s_ring_w;
    d.radius = RING_R + s_ring_w / 2;   // LVGL's radius is the outer edge
    d.rounded = 1;
    d.color = lv_color_white();
    d.start_angle = RING_START;
    d.end_angle = (RING_START + RING_SPAN / 10) % 360;
    d.opa = RING_TRACK_OPA * s_ring_fade / 255;
    lv_draw_arc(layer, &d);
    int x, y;
    int end = music_ring_point(s_ring_pos, &x, &y);
    if (s_ring_pos > 0) {
        d.end_angle = end == RING_START ? (end + 1) % 360 : end;
        d.opa = s_ring_fade;
        lv_draw_arc(layer, &d);
    }
    if (s_ring_knob) {
        lv_draw_rect_dsc_t r;
        lv_draw_rect_dsc_init(&r);
        r.bg_color = lv_color_white();
        r.bg_opa = s_ring_fade;
        r.radius = LV_RADIUS_CIRCLE;
        lv_area_t a = { c.x1 + x - RING_KNOB / 2, c.y1 + y - RING_KNOB / 2, c.x1 + x + RING_KNOB / 2, c.y1 + y + RING_KNOB / 2 };
        lv_draw_rect(layer, &r, &a);
    }
}
static void ring_inval(int pa, int pb)   // the ring between two travels, knob and all
{
    if (!s_ring) return;
    if (pa < 0 || pb < 0) { lv_obj_invalidate(s_ring); return; }
    if (pa > pb) { int t = pa; pa = pb; pb = t; }
    lv_area_t c;
    lv_obj_get_coords(s_ring, &c);
    int x0 = 9999, y0 = 9999, x1 = -9999, y1 = -9999;
    for (int p = pa;; p += 2) {
        if (p > pb) p = pb;
        int x, y;
        music_ring_point(p, &x, &y);
        x0 = LV_MIN(x0, x); y0 = LV_MIN(y0, y); x1 = LV_MAX(x1, x); y1 = LV_MAX(y1, y);
        if (p == pb) break;
    }
    int m = RING_KNOB / 2 + 4;
    lv_area_t a = { c.x1 + x0 - m, c.y1 + y0 - m, c.x1 + x1 + m, c.y1 + y1 + m };
    lv_obj_invalidate_area(s_ring, &a);
}
static void ring_set(int pos)
{
    if (pos == s_ring_pos) return;
    ring_inval(s_ring_pos, pos);
    s_ring_pos = pos;
    s_rc_moved = esp_timer_get_time();   // the cache waits for it to stand still
}
static void ring_width(int w, bool knob)
{
    if (w == s_ring_w && knob == s_ring_knob) return;
    s_ring_w = w;
    s_ring_knob = knob;
    s_rc_moved = esp_timer_get_time();
    if (s_ring) lv_obj_invalidate(s_ring);
}
static void ring_sync(void)   // the speakers' volume, unless a finger or a button press has it
{
    if (!s_ring || s_ring_held || s_vol_held) return;
    ring_set(s_d->now.ok ? music_vol_to_pos_cap(s_d->now.volume, VOL_CAP) : -1);   // above the limit: full
}
// ---- the volume screen (option D): while the ring is held, or the side buttons step, Music goes dim under
// black at VG_DIM % (Now playing faint behind), the ring stays white over it, and the volume shows large in the upper
// half (a thumb on the ring covers the middle): Inter 150 px digits, a 70 px %, the group's name under it. Music is
// drawn once, as it is, into a lent frame block (a face frame, bigbuf_get) and shown as a still, OPAQUE picture whose
// darkness is mixed in as it's copied to the screen: the pages under it are never drawn, the fade in and out only
// changes how dark it is (an lv_anim, every frame, VG_FADE_MS, ease-out), and at the end of the fade out the picture
// equals the live page, so the page takes over with nothing to see. While a finger slides only the ring's stretch and
// the number's box are drawn again. No block free: a flat dark layer instead. The block goes back when the screen has
// faded (after a release, or VG_BTN_MS after the last button press), on a call or an alert over Music, and when Music
// closes. Showing it changes no volume.
#define VG_DIM       72         // % black over Music
#define VG_FLAT      0x141414   // no block free: this flat colour (about the dimmed picture's average)
#define VG_FADE_MS   200
#define VG_BTN_MS    1000
#define VG_NAME_GAP  12         // the name's top this far under the number's box
#define VG_NAME_OPA  153        // 60% white
#define VG_K_FULL    32         // the picture as it is (no dim): 32/32 kept
#define VG_K_DIM     ((100 - VG_DIM) * 32 + 50) / 100   // 9/32 kept: VG_DIM % black
static lv_obj_t *s_vg, *s_vg_num, *s_vg_name;
static uint16_t *s_vg_px;        // Music as it was, undimmed (the lent block)
static int s_vg_k;               // how much of it is kept now, 0..32 (set when built: no .data in internal RAM)
static int s_vg_dir;             // +1 coming in, -1 going, 0 still
static bool s_vg_on, s_vg_dots;  // shown; the page dots were showing before it
static int s_vg_frames;          // the fade's frames, for its log line
static int64_t s_vg_t0;
// one battery.log line a volume screen: how it was made, its fades, and the frames while it was up and still
static struct { int shot_ms, in_f, in_ms, out_f, out_ms, n; int64_t sum, max, last; bool lent; } s_vgl;
static void vg_frame(int64_t t)   // every frame drawn while it's up and not fading (swipe_frames)
{
    if (s_vgl.last && t - s_vgl.last < 200000) {
        int64_t d = t - s_vgl.last;
        s_vgl.sum += d; s_vgl.n++;
        if (d > s_vgl.max) s_vgl.max = d;
    }
    s_vgl.last = t;
}
static void vg_log(void)
{
    use_log("volume screen: %s %d ms, in %d frames %d ms, out %d frames %d ms, slide %d frames every %d ms, slowest %d ms",
            s_vgl.lent ? "lent block" : "flat", s_vgl.shot_ms, s_vgl.in_f, s_vgl.in_ms, s_vgl.out_f, s_vgl.out_ms,
            s_vgl.n, s_vgl.n ? (int)(s_vgl.sum / s_vgl.n / 1000) : 0, (int)(s_vgl.max / 1000));
    memset(&s_vgl, 0, sizeof(s_vgl));
}

static void vg_drop(void)   // gone at once, the block given back
{
    if (!s_vg) return;
    lv_anim_delete(s_vg, NULL);
    if (s_vg_on) vg_log();
    s_vg_on = false;
    s_vg_dir = 0;
    s_vg_k = VG_K_FULL;
    hide(s_vg, true);
    hide(s_vg_num, true);
    hide(s_vg_name, true);
    lv_obj_set_style_bg_opa(s_vg, 0, 0);
    if (s_vg_px) {
        bigbuf_put(s_vg_px);
        s_vg_px = NULL;
    }
    if (s_vg_dots) hide(s_dots, false);
    s_vg_dots = false;
}
// the picture, darkened as it's copied: straight into the screen's strip (opaque, nothing under it drawn)
static void vg_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    if (!s_vg_px || !lv_area_intersect(&c, &s_vg->coords, &layer->_clip_area)) return;
    if (layer->color_format == LV_COLOR_FORMAT_RGB565 && layer->draw_buf && layer->opa >= LV_OPA_MAX) {
        if (!ui_layer_drain(layer, "music volume")) return;   // what was asked for before first (as ui_backdrop)
        if (!lv_area_intersect(&c, &c, &layer->buf_area)) return;
        uint32_t stride = layer->draw_buf->header.stride;
        int w = c.x2 - c.x1 + 1;
        for (int32_t y = c.y1; y <= c.y2; y++) {
            const uint16_t *src = s_vg_px + (size_t)(y - s_vg->coords.y1) * PAGE_W + (c.x1 - s_vg->coords.x1);
            uint16_t *d = (uint16_t *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * stride +
                                       (size_t)(c.x1 - layer->buf_area.x1) * 2);
            music_dim565_to(src, d, w, s_vg_k);
        }
        return;
    }
    // any other layer (a snapshot of Music, a see-through parent's): plain, through LVGL, dimmed by a black rect
    lv_image_dsc_t dsc = dsc_for(s_vg_px, PAGE_W);
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = &dsc;
    lv_draw_image(layer, &d, &s_vg->coords);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_black();
    r.bg_opa = (lv_opa_t)((VG_K_FULL - s_vg_k) * 255 / VG_K_FULL);
    lv_draw_rect(layer, &r, &s_vg->coords);
}
static void vg_cover_cb(lv_event_t *e)   // the picture is opaque: LVGL skips the pages under it
{
    lv_cover_check_info_t *info = lv_event_get_param(e);
    if (info->res == LV_COVER_RES_MASKED) return;
    if (s_vg_px && lv_area_is_in(info->area, &s_vg->coords, 0)) info->res = LV_COVER_RES_COVER;
}
static void vg_level(int t)   // the fade's place, 0 (none) .. 256 (whole): the dim, the number and the name
{
    if (s_vg_px) {
        int k = VG_K_FULL - (VG_K_FULL - VG_K_DIM) * t / 256;
        if (k != s_vg_k) {
            s_vg_k = k;
            lv_obj_invalidate(s_vg);
        }
    } else lv_obj_set_style_bg_opa(s_vg, (lv_opa_t)(t * 255 / 256), 0);
    lv_obj_set_style_text_opa(s_vg_num, (lv_opa_t)(t * 255 / 256), 0);
    lv_obj_set_style_text_opa(s_vg_name, (lv_opa_t)(t * VG_NAME_OPA / 256), 0);
}
static int s_vg_t;   // the fade's place now (0..256)
static void vg_anim_cb(void *o, int32_t t)
{
    (void)o;
    s_vg_t = t;
    s_vg_frames++;
    vg_level(t);
}
static void vg_anim_done(lv_anim_t *a)
{
    (void)a;
    int ms = (int)((esp_timer_get_time() - s_vg_t0) / 1000);
    ESP_LOGI(TAG, "volume screen: fade %s, %d frames in %d ms", s_vg_dir > 0 ? "in" : "out", s_vg_frames, ms);
    if (s_vg_dir > 0) { s_vgl.in_f = s_vg_frames; s_vgl.in_ms = ms; }
    else { s_vgl.out_f = s_vg_frames; s_vgl.out_ms = ms; }
    s_vgl.last = 0;
    if (s_vg_dir < 0) vg_drop();   // the picture is the page again: the page takes over
    else s_vg_dir = 0;
}
static void vg_fade(int dir)
{
    s_vg_dir = dir;
    lv_anim_delete(s_vg, NULL);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_vg);
    lv_anim_set_exec_cb(&a, vg_anim_cb);
    lv_anim_set_values(&a, s_vg_t, dir > 0 ? 256 : 0);
    lv_anim_set_duration(&a, VG_FADE_MS * abs((dir > 0 ? 256 : 0) - s_vg_t) / 256 + 1);   // from where it is
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, vg_anim_done);
    s_vg_frames = 0;
    s_vg_t0 = esp_timer_get_time();
    lv_anim_start(&a);
}
// Music as it is now (the pages and the backdrop, nothing over them) into a lent frame block, undimmed
static bool vg_shoot(void)
{
    if (bigbuf_fixed_free() <= 0) return false;   // never a new full-size buffer: the flat layer instead
    uint16_t *px = bigbuf_get(PAGE_W * 466 * 2, false);
    if (!px) return false;
    int64_t t0 = esp_timer_get_time();
    bool dots = !lv_obj_has_flag(s_dots, LV_OBJ_FLAG_HIDDEN), btn = s_btn_pill && !lv_obj_has_flag(s_btn_pill, LV_OBJ_FLAG_HIDDEN);
    hide(s_ring, true); hide(s_dots, true); hide(s_btn_pill, true);
    lv_draw_buf_t db;
    lv_result_t r = lv_draw_buf_init(&db, PAGE_W, 466, LV_COLOR_FORMAT_RGB565, PAGE_W * 2, px, PAGE_W * 466 * 2);
    if (r == LV_RESULT_OK) r = lv_snapshot_take_to_draw_buf(s_panel, LV_COLOR_FORMAT_RGB565, &db);
    hide(s_ring, false); hide(s_dots, !dots); hide(s_btn_pill, !btn);
    if (r != LV_RESULT_OK || db.header.w != PAGE_W || db.header.h != 466) {
        ESP_LOGW(TAG, "volume screen: Music couldn't be drawn into the block, the flat layer");
        bigbuf_put(px);
        return false;
    }
    s_vg_px = px;
    s_vg_k = VG_K_FULL;
    s_vgl.lent = true;
    s_vgl.shot_ms = (int)((esp_timer_get_time() - t0) / 1000);
    lv_obj_set_style_bg_opa(s_vg, 0, 0);
    ESP_LOGI(TAG, "volume screen: Music drawn into a lent block in %d ms", (int)((esp_timer_get_time() - t0) / 1000));
    return true;
}
static void vg_place(const char *txt)   // the number as high as the ring lets it (music_vg_num_y), the name under it
{
    lv_point_t sz;
    lv_text_get_size(&sz, txt, &inter_semibold_150_vol, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int cy = music_vg_num_y(sz.x / 2, sz.y);
    at(s_vg_num, 233, cy);
    at(s_vg_name, 233, cy + sz.y / 2 + VG_NAME_GAP + 12);
}
static void vg_show(int v, bool held)   // the ring held (the knob) or the side buttons (none): it never sends a volume
{
    (void)held;   // the knob is the ring's own (ring_width): the screen is the same
    if (!s_vg || !s_panel) return;
    char b[16];
    snprintf(b, sizeof(b), "%d%%", v < 0 ? 0 : v > 100 ? 100 : v);
    if (strcmp(lv_label_get_text(s_vg_num), b)) {
        bool wider = strlen(b) != strlen(lv_label_get_text(s_vg_num));
        set_text(s_vg_num, b);
        if (wider) vg_place(b);   // 9% -> 10% -> 100%: only when its width changes
    }
    if (s_vg_on && s_vg_dir >= 0) return;   // already up (or coming): only the number
    if (!s_vg_on) {
        s_vg_on = true;
        if (!s_vg_px && !vg_shoot()) {   // the flat layer
            lv_obj_set_style_bg_color(s_vg, lv_color_hex(VG_FLAT), 0);
            ESP_LOGI(TAG, "volume screen: no frame block free, the flat layer");
        }
        char g[64];
        group_label(g, sizeof(g));
        set_text(s_vg_name, g);
        vg_place(b);
        s_vg_dots = !lv_obj_has_flag(s_dots, LV_OBJ_FLAG_HIDDEN);
        hide(s_dots, true);
        s_vg_t = 0;
        vg_level(0);
        hide(s_vg, false);
        hide(s_vg_num, false);
        hide(s_vg_name, false);
    }
    vg_fade(1);   // in (or back in, mid-fade, from where it was)
}
static void vg_hide(void)   // fades out over VG_FADE_MS, then gives the block back
{
    if (!s_vg_on || s_vg_dir < 0) return;
    vg_fade(-1);
}
static void vg_build_under(void)   // on the panel, over the pages and the backdrop, under the ring
{
    s_vg = lv_obj_create(lv_obj_get_parent(s_strip));
    lv_obj_remove_style_all(s_vg);
    lv_obj_remove_flag(s_vg, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_vg, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_size(s_vg, PAGE_W, 466);
    lv_obj_set_pos(s_vg, 0, 0);
    lv_obj_add_event_cb(s_vg, vg_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(s_vg, vg_cover_cb, LV_EVENT_COVER_CHECK, NULL);
    hide(s_vg, true);
    s_vg_k = VG_K_FULL;
}
static void vg_build_over(void)   // over the ring
{
    lv_obj_t *p = lv_obj_get_parent(s_strip);
    s_vg_num = label(p, &inter_semibold_150_vol, 0xFFFFFF, "0%");
    s_vg_name = one_line(label(p, &inter_semibold_20, 0xFFFFFF, ""), 280);
    lv_obj_set_style_text_align(s_vg_name, LV_TEXT_ALIGN_CENTER, 0);
    vg_place("0%");
    hide(s_vg_num, true);
    hide(s_vg_name, true);
}

static void ring_hold(bool on, int v)   // a finger on the ring: thick, the knob, the volume screen over Music
{
    s_ring_held = on;
    ring_width(on ? RING_W_HELD : RING_W, on);
    if (on) vg_show(v, true);
    else vg_hide();
}
static void ring_build(lv_obj_t *pg)
{
    (void)pg;
    vg_build_under();   // the volume screen's dimmed picture: under the ring
    // one ring over the page strip, for Now playing and Controls alike (strip_apply fades it toward Speakers)
    s_ring = lv_obj_create(lv_obj_get_parent(s_strip));
    lv_obj_remove_style_all(s_ring);
    lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE |
                               LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(s_ring, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_ADV_HITTEST);
    lv_obj_set_size(s_ring, PAGE_W, 466);
    lv_obj_set_pos(s_ring, 0, 0);
    lv_obj_add_event_cb(s_ring, ring_no_hit, LV_EVENT_HIT_TEST, NULL);
    lv_obj_add_event_cb(s_ring, ring_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    s_ring_pos = -1;
    vg_build_over();    // its number and the group's name: over the ring
}

// ---- the side buttons in Music (hw_volume.c sends each step here): the group's volume, MUSIC_BTN_STEP a press,
// held a step every 250 ms, stopped at its limit; the ring thickens a moment and a small pill says the level. The
// top button's power hold (3 s) puts back the level the press began at. Sent at most every 300 ms while it
// steps, and once more as the press ends, so a held button doesn't queue a speaker call per step.
static _Atomic int s_btn_steps, s_btn_end;
static int s_btn_before = -1;
static int64_t s_btn_sent;
static bool s_btn_pending;
static lv_timer_t *s_btn_timer;
static void btn_settle(lv_timer_t *t)
{
    lv_timer_pause(t);
    if (!s_ring_held) {
        ring_width(RING_W, false);
        vg_hide();   // VG_BTN_MS after the last press
    }
}
static void btn_show(int v)
{
    char b[24];
    snprintf(b, sizeof(b), "%d%%", v);
    set_text(s_btn_pill_l, b);   // (the pill stays hidden: the volume screen says it)
    ring_set(music_vol_to_pos_cap(v, VOL_CAP));
    ring_width(RING_W_HELD, false);
    vg_show(v, false);   // the dimmed screen and the big number, no knob
    // (Controls has no volume row: the ring shows it)
    if (vp_open() && s_nsl > 1) pill_show(&s_sl[0], v);   // "All speakers"
    lv_timer_reset(s_btn_timer);
    lv_timer_resume(s_btn_timer);
}
static void btn_cb(void *arg)   // LVGL task, display lock held
{
    (void)arg;
    int steps = atomic_exchange(&s_btn_steps, 0), end = atomic_exchange(&s_btn_end, 0);
    if (!s_d || !s_panel || !s_btn_pill) return;
    int v = s_d->now.volume;
    if (steps) {
        if (s_btn_before < 0) s_btn_before = v;
        s_vol_held = true;   // the speakers' older numbers don't pull it back mid-press
        int nv = v;
        for (int i = 0; i < abs(steps); i++) nv = music_btn_vol(nv, steps > 0 ? 1 : -1, VOL_CAP);
        if (nv != v) {
            v = s_d->now.volume = nv;
            s_btn_pending = true;
            if (!cam_quiet_now() && !audio_incognito()) haptic_click("detent", false);   // a light tick; never at night or in Silent
        }
        btn_show(v);
        if (s_btn_pending && now_ms() - s_btn_sent > 300) {
            s_btn_sent = now_ms();
            s_btn_pending = false;
            send_volume("", v);
        }
    }
    if (end == 2 && s_btn_before >= 0 && s_btn_before != v) {   // the power hold: as it was
        v = s_d->now.volume = s_btn_before;
        s_btn_pending = true;
        btn_show(v);
        ESP_LOGI(TAG, "top button held: power hold, Sonos volume back to %d%%", v);
    }
    if (end) {
        if (s_btn_pending) {
            s_btn_sent = now_ms();
            s_btn_pending = false;
            send_volume("", v);
        }
        s_btn_before = -1;
        s_vol_held = false;
    }
}
void music_hw_volume(int ev)   // any task: a step (HWVOL_EV_UP / DOWN), or the press over (DONE / UNDO)
{
    if (!s_d) return;
    if (ev == HWVOL_EV_UP || ev == HWVOL_EV_DOWN) atomic_fetch_add(&s_btn_steps, ev);
    else atomic_store(&s_btn_end, ev == HWVOL_EV_UNDO ? 2 : 1);
    bsp_display_lock(-1);
    lv_async_call(btn_cb, NULL);
    bsp_display_unlock();
}
static void btn_build(lv_obj_t *panel)
{
    s_btn_pill = box(panel, LV_SIZE_CONTENT, 44, LV_RADIUS_CIRCLE, 0x1C1C1E);
    lv_obj_set_style_pad_hor(s_btn_pill, 18, 0);
    lv_obj_set_flex_flow(s_btn_pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_btn_pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_btn_pill, 8, 0);
    label(s_btn_pill, &lv_font_montserrat_20, 0xFFFFFF, LV_SYMBOL_VOLUME_MAX);
    s_btn_pill_l = label(s_btn_pill, &inter_semibold_20, 0xFFFFFF, "");
    at(s_btn_pill, 233, NP_ART_Y);   // over the cover, where the ring's big number shows
    hide(s_btn_pill, true);
    s_btn_timer = lv_timer_create(btn_settle, VG_BTN_MS, NULL);
    lv_timer_pause(s_btn_timer);
}

// ---- lists (Recent, Speakers): a page-high column that scrolls when it's long;
// rows run wide and the round glass may clip them (owner likes that)
static lv_obj_t *list_page(lv_obj_t *pg, const char *title, const char *subtitle, lv_obj_t **sub)
{
    lv_obj_t *l = lv_obj_create(pg);
    lv_obj_remove_style_all(l);
    lv_obj_set_size(l, PAGE_W, 466);
    lv_obj_add_flag(l, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM);
    // the shared rubber band past the ends while it scrolls (owner, 17 Dec 4:37 PM). Not ui_page_follow's
    // stretch: a list resting at an end hands up/down to the chat or the drawer (owner, 11 Dec 8:37),
    // and drag_tick takes those (list_settle undoes the few px LVGL may have moved first)
    ui_scroll_rubber(l);
    lv_obj_set_scroll_dir(l, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(l, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(l, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(l, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(l, 34, 0);
    lv_obj_set_style_pad_bottom(l, 80, 0);
    lv_obj_set_style_pad_row(l, UI_CARD_GAP, 0);   // the card library's gap between cards
    glow_label(l, &inter_bold_28, 0xFFFFFF, title);
    lv_obj_t *s = glow_line(glow_label(l, &inter_semibold_17, 0xFFFFFF, subtitle), 300, LV_TEXT_ALIGN_CENTER);   // white, semibold (owner, 13 Dec 7:18 PM; 16 Dec 5:47 PM: thin read grey)
    lv_obj_set_style_pad_bottom(s, 6, 0);
    if (sub) *sub = s;
    ui_cache_list(l);   // a settled card's text and thumbnail are drawn once, then replayed (ui_cache.c)
    return l;
}

// A list card: the shared ui_card (owner approved the card library, 13 Dec), wide (the round glass
// may clip it), the whole card the button. `trail` px on the right are kept clear of the text for
// a tick or the equalizer.
#define LIST_CARD_W 420
#define CARD_TRAIL  56
// the Speakers sheet's rows (27 Dec mockup): low rows, the circle a big target of its own on the right
#define SHEET_ROW_H   66
#define SHEET_ROW_GAP 8
#define SHEET_LEAD    24     // no icon: the name starts near the card's edge
#define SHEET_DOT_HIT 58     // the circle's touch target
#define SHEET_TRAIL   (SHEET_DOT_HIT + 4 + 1 + 10)   // the text stops before the divider
static lv_obj_t *list_card(lv_obj_t *list, bool trail, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *c = ui_card_create(list, LIST_CARD_W);
    lv_obj_set_style_margin_bottom(c, 0, 0);   // the list's pad_row is the gap
    if (trail) ui_card_set_trail(c, CARD_TRAIL);   // the text stops short of the tick or equalizer
    pressable(c, cb, ud);
    return c;
}

static void equalizer(lv_obj_t *r)   // the one playing now
{
    static const int h[] = { 12, 22, 16 };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = box(r, 5, h[i], 1, 0xFFFFFF);
        lv_obj_align(b, LV_ALIGN_RIGHT_MID, -22 - (2 - i) * 8, 11 - h[i] / 2);
    }
}

// ---- 5. Recent: chunky cards, the art, the title, the grey line, the service
static void pend_art(const char *art);
static void rec_cb(lv_event_t *e)
{
    if (s_swiped) return;
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    ESP_LOGI(TAG, "play recent %s", s_rec_ids[i]);
    int64_t t0 = now_ms();
    s_play_res = 0;
    post_job(J_PLAY, NULL, s_rec_ids[i]);   // ahead of anything waiting (post_job)
    // shown at once, in this tick (owner, 19 Dec 7:55 AM: "hard to know if it worked"): its name,
    // "Starting…" and its cover, until the speakers say it's playing, or not (music_tick)
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_pend.on = i < s_d->nrec;
    if (s_pend.on) {
        snprintf(s_pend.title, sizeof(s_pend.title), "%s", s_d->rec[i].title);
        snprintf(s_pend.art, sizeof(s_pend.art), "%s", s_d->rec[i].art);
    }
    s_pend.t0 = t0;
    xSemaphoreGive(s_mu);
    go_page(PG_NOW, 0);   // back to Now playing as it starts
    if (s_pend.on) {
        now_fill();
        pend_art(s_pend.art);
        ESP_LOGI(TAG, "recent: tap->shown %d ms", (int)(now_ms() - t0));
    }
}

static void thumb_set(lv_obj_t *img, const char *id)
{
    for (int k = 0; k < THUMB_SLOTS; k++)
        if (s_thumb[k].px && *id && !strcmp(s_thumb[k].id, id)) {
            lv_image_set_src(img, &s_thumb[k].dsc);
            return;
        }
}

static void rec_fill(void)
{
    // cards after the title (and its empty subtitle). Each entry plays on the room Music controls now
    // (the chip), so its grey line names no room: its kind and when, only
    while (lv_obj_get_child_count(s_rec_list) > 2) lv_obj_delete(lv_obj_get_child(s_rec_list, 2));
    hide(s_rec_sub, true);
    for (int i = 0; i < MAX_REC; i++) { s_rec_img[i] = NULL; s_rec_img_id[i][0] = 0; }
    if (!s_d->nrec) {
        lv_obj_t *l = one_line(label(s_rec_list, &inter_semibold_17, 0xFFFFFF, s_d->rec_never
                               ? "Needs your Mac to list what you played." : "Play something on Sonos and it shows up here."), 320);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    // the card library (13 Dec): the cover in the lead slot, the title, a grey line like
    // "Playlist · Office + 5 · 57 min" ("Playing · Office + 5" for the one playing, first, with
    // the white equalizer on the right)
    for (int i = 0; i < s_d->nrec; i++) {
        const mrec_t *m = &s_d->rec[i];
        snprintf(s_rec_ids[i], sizeof(s_rec_ids[i]), "%s", m->id);
        lv_obj_t *c = list_card(s_rec_list, m->playing, rec_cb, (void *)(intptr_t)i);
        ui_card_set_lead(c, THUMB_INSET + THUMB_N + THUMB_GAP);   // bigger covers, a gap before the text
        lv_obj_t *lead = ui_card_lead(c);
        lv_obj_t *ph = box(lead, THUMB_N, THUMB_N, THUMB_R, 0x3A3A3C);   // till the cover comes
        lv_obj_align(ph, LV_ALIGN_LEFT_MID, THUMB_INSET, 0);
        lv_obj_center(label(ph, &lv_font_montserrat_22, 0x6A6A6E, LV_SYMBOL_AUDIO));
        lv_obj_t *img = lv_image_create(lead);
        lv_obj_set_size(img, THUMB_N, THUMB_N);
        lv_obj_set_style_radius(img, THUMB_R, 0);   // rounds itself (no clip_corner: see s_art)
        lv_obj_align(img, LV_ALIGN_LEFT_MID, THUMB_INSET, 0);
        lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
        s_rec_img[i] = img;
        snprintf(s_rec_img_id[i], sizeof(s_rec_img_id[i]), "%s", m->art);
        thumb_set(img, m->art);
        ui_card_set_main(c, m->title);
        // only the playing title scrolls when it's long (one marquee, not a page of them moving
        // under every swipe); the rest end in "..."
        if (m->playing) lv_label_set_long_mode(ui_card_main_label(c), LV_LABEL_LONG_SCROLL_CIRCULAR);
        char line[96];
        if (m->playing) snprintf(line, sizeof(line), *m->room ? "Playing \xc2\xb7 %s" : "Playing", m->room);
        else music_rec_line(line, sizeof(line), m->kind, "", m->ago);   // no old room: it plays where Music is now
        ui_card_set_sub(c, line);
        lv_obj_set_style_text_color(ui_card_sub_label(c), lv_color_hex(0xFFFFFF), 0);   // white, not the library's grey (owner, 16 Dec 5:47 PM: hard to see)
        if (m->playing) equalizer(c);
    }
}

// ---- 4. Speakers: multi-select; a tap adds the room to the music or takes it out
static void radio_set(lv_obj_t *c, bool on)
{
    lv_obj_set_style_bg_color(c, lv_color_hex(on ? COL_GREEN : 0x000000), 0);
    lv_obj_set_style_bg_opa(c, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(c, on ? 0 : 3, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(0x5A5A5E), 0);
    hide(lv_obj_get_child(c, 0), !on);   // the tick
}

static lv_obj_t *radio(lv_obj_t *r, bool on)
{
    lv_obj_t *c = box(r, 38, 38, LV_RADIUS_CIRCLE, COL_GREEN);   // the card library's tick (13 Dec)
    lv_obj_center(label(c, &lv_font_montserrat_22, 0x000000, LV_SYMBOL_OK));
    radio_set(c, on);
    lv_obj_align(c, LV_ALIGN_RIGHT_MID, -22, 0);
    return c;
}

static int room_index(const char *name)
{
    for (int i = 0; i < s_d->nr; i++) if (!strcmp(s_d->rooms[i].name, name)) return i;
    return -1;
}
static int64_t s_toggled_at;   // the list re-sorts once a toggle has settled
// The circle: the room into the group Puffs controls, or out of it; the sheet stays open and the chip says "+ N"
static void room_cb(lv_event_t *e)
{
    if (s_swiped) return;
    int row = (int)(intptr_t)lv_event_get_user_data(e);
    if (row < 0 || row >= MAX_ROOMS) return;
    int i = room_index(s_room_names[row]);   // rows are sorted: a row knows its room by name
    if (i < 0) return;
    s_toggled_at = now_ms();
    ESP_LOGI(TAG, "speaker %s: %s", s_d->rooms[i].name, s_d->rooms[i].selected ? "out" : "in");
    int on = 0;
    for (int k = 0; k < s_d->nr; k++) on += s_d->rooms[k].selected;
    // the tick moves at once (the bridge confirms); the last one stays ticked: it pauses instead
    if (!music_untick_allowed(s_d->rooms[i].selected, on)) {
        snprintf(s_d->now.state, sizeof(s_d->now.state), "paused");
    } else {
        s_d->rooms[i].selected = !s_d->rooms[i].selected;
        s_d->now.nmem = on + (s_d->rooms[i].selected ? 1 : -1);   // the chip's "+ N" at once, too
    }
    s_d->fresh_now = true;
    use_log("speakers sheet: %s %s", s_d->rooms[i].name, s_d->rooms[i].selected ? "in" : "out");
    post_job(J_ROOM, "toggle", s_d->rooms[i].name);   // (fresh_now: music_tick's spk_fill moves its circle)
}
// The name: control that room's group (nothing regroups), its rooms to the top, and the sheet closes
static void room_pick_cb(lv_event_t *e)
{
    if (s_swiped) return;
    int row = (int)(intptr_t)lv_event_get_user_data(e);
    if (row < 0 || row >= MAX_ROOMS) return;
    int i = room_index(s_room_names[row]);
    if (i < 0) return;
    const char *lead = *s_d->rooms[i].with ? s_d->rooms[i].with : s_d->rooms[i].name;
    char name[40];
    snprintf(name, sizeof(name), "%s", lead);
    int n = 0;
    for (int k = 0; k < s_d->nr; k++) {   // the group it's in is the one Puffs controls now: on top next time
        mroom_t *m = &s_d->rooms[k];
        m->selected = !strcmp(m->name, name) || !strcmp(m->with, name);
        n += m->selected;
    }
    ESP_LOGI(TAG, "speakers sheet: control %s", name);
    use_log("speakers sheet: control %s (%d rooms)", name, n);
    post_job(J_ROOM, "select", name);
    chip_room(name, n);   // at once; the speakers' answer fills in the rest
    pick_show(false);
}

// The rows stay put while their rooms do: a refresh only changes the circle and the grey line. Rebuilding them
// every update deleted the card under the finger, so a tap on the card was lost (11 Dec: a tap
// right on the icon only sometimes selected).
static lv_obj_t *s_spk_card[MAX_ROOMS], *s_spk_radio[MAX_ROOMS];
static int s_spk_n = -1;
// rows in order: the rooms in the group Puffs controls first (11 Dec); s_room_names[row] is the room
static bool spk_same_rooms(void)   // the same rooms, in any order
{
    if (s_spk_n != s_d->nr) return false;
    for (int r = 0; r < s_d->nr; r++) if (room_index(s_room_names[r]) < 0) return false;
    return true;
}
static bool spk_in_order(const int *ord)
{
    for (int r = 0; r < s_d->nr; r++) if (strcmp(s_room_names[r], s_d->rooms[ord[r]].name)) return false;
    return true;
}
// A room in the music says what plays, not "Playing with <its leader>" (11 Dec): the leader's line
// ("Playing · Apple Music"), "In this group" for the others in it, "With <leader>" for a room in another group
static void spk_line(const mroom_t *m, char *out, size_t n)
{
    music_sheet_line(m->selected, m->with, m->line, out, n);
}
static void spk_drop_rows(void)
{
    while (lv_obj_get_child_count(s_spk_list) > 2) lv_obj_delete(lv_obj_get_child(s_spk_list, 2));
    s_spk_n = -1;
}
// One room's row (SHEET_ROW_H): the name and its grey line (a tap: control it), then a divider and the circle
// (a SHEET_DOT_HIT px target of its own: in or out)
static lv_obj_t *sheet_row(int r, const mroom_t *m)
{
    lv_obj_t *c = ui_card_create(s_spk_list, LIST_CARD_W);
    lv_obj_set_style_margin_bottom(c, 0, 0);   // the list's pad_row is the gap
    ui_card_set_height(c, SHEET_ROW_H);
    ui_card_set_lead(c, SHEET_LEAD);
    ui_card_set_trail(c, SHEET_TRAIL);
    pressable(c, room_pick_cb, (void *)(intptr_t)r);
    lv_obj_t *div = box(c, 1, SHEET_ROW_H - 26, 0, 0x5A5A5E);   // the circle, divided off
    lv_obj_align(div, LV_ALIGN_RIGHT_MID, -(SHEET_DOT_HIT + 4), 0);
    lv_obj_t *hit = box(c, SHEET_DOT_HIT, SHEET_DOT_HIT, LV_RADIUS_CIRCLE, 0x000000);
    lv_obj_set_style_bg_opa(hit, LV_OPA_TRANSP, 0);
    lv_obj_align(hit, LV_ALIGN_RIGHT_MID, -4, 0);
    pressable(hit, room_cb, (void *)(intptr_t)r);
    lv_obj_t *dot = s_spk_radio[r] = radio(hit, m->selected);
    lv_obj_center(dot);
    char ln[64];
    spk_line(m, ln, sizeof(ln));
    ui_card_set_main(c, m->name);
    ui_card_set_sub(c, ln);
    lv_obj_set_style_text_color(ui_card_sub_label(c), lv_color_hex(0xFFFFFF), 0);   // white (13 Dec; 16 Dec 5:47 PM)
    return c;
}

static void spk_fill(void)
{
    if (!pick_open()) return;   // rows only while the sheet shows
    bool sel[MAX_ROOMS];
    int ord[MAX_ROOMS];
    for (int i = 0; i < s_d->nr; i++) sel[i] = s_d->rooms[i].selected;
    music_order_selected(sel, s_d->nr, ord);
    bool same = spk_same_rooms();
    // re-sorted only when nothing's under the finger and the last toggle has settled (2 s);
    // till then the rows stay put and only change in place
    bool scrolled = lv_obj_get_scroll_y(s_spk_list);   // you're reading down the list
    bool resort = same && !spk_in_order(ord) && !s_finger_down && now_ms() - s_toggled_at > 2000
                  && !lv_obj_is_scrolling(s_spk_list) && !scrolled;
    if (same && !resort) {
        for (int r = 0; r < s_d->nr; r++) {
            const mroom_t *m = &s_d->rooms[room_index(s_room_names[r])];
            char ln[64];
            spk_line(m, ln, sizeof(ln));
            ui_card_set_sub(s_spk_card[r], ln);
            radio_set(s_spk_radio[r], m->selected);
        }
        return;
    }
    if (s_spk_n >= 0 && (s_finger_down || (!same && scrolled))) return;   // new rooms: once the finger is up, at the top
    spk_drop_rows();
    s_spk_n = s_d->nr;
    for (int r = 0; r < s_d->nr; r++) {
        const mroom_t *m = &s_d->rooms[ord[r]];
        snprintf(s_room_names[r], sizeof(s_room_names[r]), "%s", m->name);
        s_spk_card[r] = sheet_row(r, m);
    }
    if (!s_d->nr) {
        lv_obj_t *l = one_line(label(s_spk_list, &inter_semibold_17, 0xFFFFFF, "Looking for your speakers..."), 300);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
}

// ---- the Speakers sheet (27 Dec: the room chip's sheet replaced both the room picker and the
// Speakers page, "since they do double-duty"): every room in a row, the group Puffs controls on top. A tap on a
// name controls that room's group (the "select" job: nothing regroups) and closes the sheet; a tap on the circle
// adds the room to the group or takes it out (the "toggle" job) and the sheet stays. Rows: spk_fill, further down.
static bool pick_open(void) { return s_pick && !lv_obj_has_flag(s_pick, LV_OBJ_FLAG_HIDDEN); }
static void pick_close_cb(lv_event_t *e) { (void)e; pick_show(false); }
static void pick_build(lv_obj_t *panel)
{
    s_pick = box(panel, PAGE_W, 466, 0, 0x000000);
    lv_obj_set_style_bg_opa(s_pick, 245, 0);
    lv_obj_set_pos(s_pick, 0, 0);
    lv_obj_add_flag(s_pick, LV_OBJ_FLAG_CLICKABLE);   // touches stop here, not on Now playing under it
    s_spk_list = list_page(s_pick, "Speakers", "Tap a name to control it", NULL);
    ui_meas_scroll(s_spk_list, "speakers scroll");   // tear meter (27 Dec)
    lv_obj_set_style_pad_row(s_spk_list, SHEET_ROW_GAP, 0);
    s_spk_n = -1;
    round_btn(s_pick, 233, 418, 56, 0x2C2C2E, LV_SYMBOL_CLOSE, &lv_font_montserrat_22, 0xFFFFFF, pick_close_cb, NULL);
    hide(s_pick, true);
}
static void pick_show(bool on)
{
    if (!s_pick) return;
    bool was = pick_open();
    hide(s_pick, !on);
    if (on && !was) ui_meas_for("speakers sheet open", 400);   // shown at once: measured 400 ms (tear meter, 27 Dec)
    if (!on && was) ui_meas_for("speakers sheet close", 400);
    if (on && !was) {
        s_spk_n = -1;   // its rows afresh, in order: the group Puffs controls on top
        spk_fill();
        lv_obj_scroll_to_y(s_spk_list, 0, LV_ANIM_OFF);
        lv_obj_move_foreground(s_pick);
        use_log("speakers sheet: open, %d rooms", s_d->nr);
    } else if (!on && was) {
        spk_drop_rows();   // its cards go with it
    }
}

// ------------------------------------------------- the finger: pages sideways, sheets up/down
// Like the chat sheet and the drawer (nav.c): the strip follows the finger 1:1,
// a little rubber band past the ends, and on release the flick is projected
// (ui_drag) and a spring with the finger's speed settles on the nearest page
// (at most one page per swipe): past halfway, or a quick flick, turns the page.
// Up and down go to nav: the drawer comes up over Music, the chat comes down.
// A drag that starts on a volume slider is the slider's, never the page's (owner, 11 Dec 8:07).
// Polled (like watch.c), so buttons and lists underneath keep their own touches.
enum { D_NONE, D_WAIT, D_PAGE, D_SHEET, D_IGNORE, D_VOL, D_VPCLOSE, D_RING, D_VPDOWN };
static lv_timer_t *s_drag_timer;

// "All speakers" while a room's slider moves: the group's volume is the rooms' average (Sonos)
static void vp_master_follow(void)
{
    int sum = 0, n = 0;
    for (int i = 0; i < s_nsl; i++) if (*s_sl[i].room) { sum += pill_now(&s_sl[i]); n++; }
    if (n) pill_show(&s_sl[0], (sum + n / 2) / n);
}

static bool hit(lv_obj_t *o, lv_point_t p, int pad)
{
    if (!o || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return false;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    return p.x >= a.x1 - pad && p.x <= a.x2 + pad && p.y >= a.y1 - pad && p.y <= a.y2 + pad;
}

// The finger on the Volume panel and the Controls volume row (owner, 11 Dec 1:07: swipes changed
// volumes by accident). Nothing is decided until it has moved 10 px (music_vol_gesture): a mostly
// vertical start is a scroll or a swipe for the whole gesture and never a volume; a volume only
// from a sideways drag that started on that slider's row, moved from where its knob was (no jump
// to the finger), so a tap never changes it.
// Music took a drag (page, slider, sheet, closing the Volume panel): LVGL may already have moved a
// list a few px (the rubber band, ui_page_follow's stretch) before drag_tick decided, and its reset
// sends that list no release. Put each back at rest, inside its ends, unstretched.
static void list_one_settle(lv_obj_t *l)
{
    if (!l) return;
    lv_obj_set_style_translate_y(l, 0, 0);
    int32_t top = lv_obj_get_scroll_top(l), bot = lv_obj_get_scroll_bottom(l);
    if (top < 0) lv_obj_scroll_by(l, 0, top, LV_ANIM_OFF);
    else if (bot < 0) lv_obj_scroll_by(l, 0, -bot, LV_ANIM_OFF);
}
static void list_settle(void)
{
    list_one_settle(s_spk_list);
    list_one_settle(s_rec_list);
    list_one_settle(s_vp_list);
}

// a press in the ring's band that's on none of the buttons inside it (they keep their taps): the ring's
static bool ring_band(lv_point_t p)
{
    if (!music_ring_hit(p.x, p.y)) return false;
    lv_obj_t *own[] = { s_chip, s_ctl_room, s_np_prev, s_np_play, s_np_next, s_prev, s_play, s_next, s_shuf, s_rep };
    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++)
        if (hit(own[i], p, 6)) return false;
    return true;
}

static void drag_tick(lv_timer_t *t)
{
    (void)t;
    static int mode = D_NONE, start_page, sl;   // sl: the slider row under the finger (-1 = the Controls row)
    static bool rg;                             // the press began on the volume ring
    static int rg_moved_ms = -1;                // it began there but moved before the hold: when (the near-miss log)
    static int rg_off, rg_r;                    // and how far off the ring's tangent it went, from how far out
    static int r_prev, r_ds;                    // the held ring: the finger's last sweep, swept since the hold
    static int64_t t_down;                      // when the finger went down (the hold's clock)
    static int v_start, v_now, v_begin, v_sent;   // v_begin: the volume when the finger took it; v_sent: the last sent
    static lv_point_t p0;
    static float off0;
    static int64_t sent_at;
    static ui_drag_t gx, gy;   // ui_drag: shared with every screen
    lv_indev_t *in = lv_indev_get_next(NULL);
    while (in && lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) in = lv_indev_get_next(in);
    if (!in || !s_panel || lv_obj_has_flag(s_panel, LV_OBJ_FLAG_HIDDEN)) { mode = D_NONE; return; }
    lv_point_t p;
    lv_indev_get_point(in, &p);
    bool pressed = lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED;
    s_finger_down = pressed;
    if (pressed && mode == D_NONE && s_vp_folding) { s_finger_down = true; return; }   // let the fold finish
    if (pressed && mode == D_NONE && pick_open()) { mode = D_IGNORE; return; }   // the Speakers sheet: its list and rows
    if (pressed && mode == D_NONE) {
        mode = D_WAIT;
        rg_moved_ms = -1;
        rg = (s_cur == PG_NOW || s_cur == PG_CTRL) && !vp_open() && !gp_spring_running(&s_off) && ring_band(p);
        t_down = esp_timer_get_time();
        s_swiped = false;
        p0 = p;
        off0 = s_off;
        start_page = s_cur;
        sl = -2;
        ui_drag_begin(&gx, p.x);
        ui_drag_begin(&gy, p.y);
        if (vp_open()) {   // only a slider's own row; the gutters beside the rows are free
            for (int i = 0; i < s_nsl; i++)
                if (hit(s_sl[i].pill, p, 0)) { sl = i; break; }
        }
        return;   // the direction decides, once it has moved
    }
    if (pressed) {
        ui_drag_move(&gx, p.x);
        ui_drag_move(&gy, p.y);
        int dx = p.x - p0.x, dy = p.y - p0.y;
        if (mode == D_VOL) {
            slider_t *s = sl == -1 ? &s_vsl : &s_sl[sl];
            int pos = music_vol_drag(v_start, dx, lv_obj_get_width(s->pill));
            int v = v_now = music_pos_to_vol_cap(pos, slider_cap(s));   // moved along the curve, 0..its limit
            if (v_begin > slider_cap(s) && pos >= 100) v = v_now = v_begin;   // above the cap (the Sonos app): left alone till dragged down
            pill_show(s, v);
            ui_detent_move(&s_vdet, v, 0, 100);
            if (sl == -1 || !*s->room) s_d->now.volume = v;
            if (sl >= 0 && *s->room && s_nsl > 1) vp_master_follow();   // "All speakers" moves along live
            if (v != v_begin && now_ms() - sent_at > 300) {   // live, a few times a second
                sent_at = now_ms();
                send_volume(sl == -1 ? "" : s_sl[sl].room, v);
            }
            return;
        }
        if (mode == D_RING) {
            if (!s_open || !nav_music_on_top()) {   // Music left, an alert or a call over it: the hold ends, nothing more sent
                ring_hold(false, v_now);
                vg_drop();   // and the volume screen's block goes back at once
                ui_detent_end();
                s_vol_held = false;
                mode = D_IGNORE;
                return;
            }
            int now = music_ring_sweep(p.x, p.y);
            r_ds += music_ring_dsweep(r_prev, now);
            r_prev = now;
            int v = v_now = music_ring_hold_vol(v_begin, r_ds, VOL_CAP);   // from where it was, 0..the limit
            int pos0 = music_vol_to_pos_cap(v_begin, VOL_CAP), lo = -pos0 * RING_SPAN / 100, hi = (100 - pos0) * RING_SPAN / 100;
            if (r_ds < lo) r_ds = lo;   // past an end: back the moment the finger turns
            if (r_ds > hi && v_begin <= VOL_CAP) r_ds = hi;
            int pos = music_vol_to_pos_cap(v, VOL_CAP);
            ring_set(pos);
            ring_hold(true, v);
            ui_detent_move(&s_vdet, v, 0, 100);
            s_d->now.volume = v;
            // live, a few times a second, one command at a time; the last one always goes on release
            if (v != v_sent && !vol_in_flight() && now_ms() - sent_at > RING_SEND_MS) {
                sent_at = now_ms();
                v_sent = v;
                send_volume("", v);
            }
            return;
        }
        if (mode == D_WAIT && rg) {
            // on the ring: a still hold, or a turn along it from the band's outer part (27 Dec), is the volume;
            // toward / away from the centre or at a slant is what it is anywhere else (music_ring_gesture)
            int ms = (int)((esp_timer_get_time() - t_down) / 1000);
            int g = music_ring_gesture(p0.x, p0.y, dx, dy, ms);
            if (g == MG_WAIT) return;
            if (g == MG_RING || g == MG_TURN) {
                mode = D_RING;
                s_vol_held = true;
                v_now = v_begin = v_sent = s_d->now.volume;   // the CURRENT volume: nothing jumps to the finger
                if (g == MG_RING) use_log("ring hold: from %d", v_begin);   // once a hold, never a frame (26 Dec)
                else use_log("ring turn: from %d, %d deg off the ring, r %d, %d ms", v_begin,
                             music_ring_off_tangent(p0.x, p0.y, dx, dy),
                             (int)lround(hypot(p0.x - RING_CX, p0.y - RING_CY)), ms);
                r_prev = music_ring_sweep(p.x, p.y);   // a turn counts from here: the 14 px that decided it move nothing
                r_ds = 0;
                bool felt = ui_micro_hold_buzz();   // a firm buzz as volume mode opens, every time (haptics off only stops it)
                use_log("ring hold: buzz %s", felt ? "played" : "off (haptics off or no motor)");
                ui_detent_begin(&s_vdet, v_now, 0, 100);
                ring_set(music_vol_to_pos_cap(v_now, VOL_CAP));
                ring_hold(true, v_now);
                s_swiped = true;
                list_settle();
                ui_press_cancel();
                lv_indev_reset(in, NULL);   // no page, no pull home, no button from here on
                lv_indev_wait_release(in);
                return;
            }
            rg = false;   // toward / away from the centre, a slant, or moved before the hold: the pull home or a page
            rg_moved_ms = ms;
            rg_off = music_ring_off_tangent(p0.x, p0.y, dx, dy);
            rg_r = (int)lround(hypot(p0.x - RING_CX, p0.y - RING_CY));
        }
        if (mode == D_WAIT) {
            int g = music_vol_gesture(dx, dy, vp_open(), sl >= -1, p0.x);
            if (g == MG_WAIT) return;   // still a tap
            if (g == MG_VOLUME) {       // sideways on a slider's row: that slider, from its knob
                slider_t *s = sl == -1 ? &s_vsl : &s_sl[sl];
                mode = D_VOL;
                s_vol_held = true;
                v_now = pill_now(s);
                v_begin = v_now;
                ui_detent_begin(&s_vdet, v_now, 0, 100);   // a click per 1 %, like every slider (owner, 17 Dec 1:04 PM)
                v_start = music_vol_to_pos_cap(v_now, slider_cap(s));   // the drag runs in slider travel (the curve)
                pill_held(s, true);   // the ring and its percent while the finger is on it
                s_swiped = true;
                list_settle();              // the Volume panel's list may have stretched first
                ui_press_cancel();
                lv_indev_reset(in, NULL);   // no page, no list scroll under it
                lv_indev_wait_release(in);
                p0 = p;                     // from here
                return;
            }
            if (vp_open()) {
                if (g == MG_CLOSE) {        // swipe right from a gutter, the title or the left edge
                    mode = D_VPCLOSE;
                    gp_spring_stop(&s_vp_x);
                } else if (music_vp_pull_closes(g, dy, p0.y, (int)lv_obj_get_scroll_y(s_vp_list), sl >= 0)) {
                    mode = D_VPDOWN;        // down from the title, or with the list at its top: back to Now playing
                    gp_spring_stop(&s_vp_y);
                } else { mode = D_IGNORE; return; }       // up/down: its list scrolls
            } else if (g == MG_PAGE) {
                mode = D_PAGE;
                if (rg_moved_ms >= 0)   // a near miss: begun on the ring, a page swipe (the angles tune on it)
                    use_log("ring band: page swipe, %d deg off the ring, r %d, %d ms", rg_off, rg_r, rg_moved_ms);
                gp_spring_stop(&s_off);
                off0 = s_off;
            } else if (music_vg_swipe_dismiss(s_vg_on && s_vg_dir >= 0, s_ring_held, g, dy)) {
                // the side buttons' dimmed volume screen still up: a swipe down takes it away at once, and only
                // that (27 Dec); a second swipe down goes home as ever. No volume sent.
                vg_drop();
                ring_width(RING_W, false);
                mode = D_IGNORE;
            } else {
                // a list scrolled away from that end scrolls first, unless the swipe started
                // at the screen's edge toward its sheet (owner, 11 Dec 8:37: top edge down =
                // chat, bottom edge up = drawer, even mid-list; ui_drag_edge, shared)
                lv_obj_t *list = s_cur == PG_RECENT ? s_rec_list : NULL;
                int edge = ui_drag_edge(p0.y, 466, UI_DRAG_EDGE_PX);
                bool from_edge = (edge < 0 && dy > 0) || (edge > 0 && dy < 0);
                if (list && !from_edge && ((dy > 0 && lv_obj_get_scroll_y(list) > 0) || (dy < 0 && lv_obj_get_scroll_bottom(list) > 0))) {
                    mode = D_IGNORE;
                    return;
                }
                mode = D_SHEET;
                if (rg_moved_ms >= 0)   // a near miss the other way: begun on the ring, the pull home
                    use_log("ring band: pull home, %d deg off the ring, r %d, %d ms", rg_off, rg_r, rg_moved_ms);
                nav_music_sheet(0, dy, 0);
            }
            s_swiped = true;
            list_settle();                  // a list that moved a few px under the finger first: back at rest
            ui_press_cancel();              // LVGL's reset sends no PRESS_LOST: the card stayed squished
            lv_indev_reset(in, NULL);       // the button under the finger gets no click
            lv_indev_wait_release(in);
            p0 = p;                         // from here, 1:1 with the finger
            dx = dy = 0;
        }
        if (mode == D_PAGE) {
            strip_apply(NULL, (int32_t)ui_carousel_follow(off0 + dx, PAGES, PAGE_W));   // 1:1, the ends stretch (ui_carousel)
        } else if (mode == D_VPCLOSE) {
            vp_apply(NULL, dx > 0 ? dx : 0);
        } else if (mode == D_VPDOWN) {
            vp_apply_y(NULL, dy > 0 ? dy : 0);   // 1:1 with the finger, never above its place
        } else if (mode == D_SHEET) {
            nav_music_sheet(1, dy, 0);
        }
        return;
    }
    // released
    if (mode == D_WAIT) {   // a tap: never a volume
        // a ring press that moved past the slop but chose no way yet (under RING_TURN_PX) is no tap (27 Dec)
        if ((p.x - p0.x) * (p.x - p0.x) + (p.y - p0.y) * (p.y - p0.y) > RING_HOLD_SLOP * RING_HOLD_SLOP) rg = false;
        if (rg && s_d->now.nmem > 1) vp_show(true, 0);                  // the ring, grouped: each speaker's own volume
        else if (vp_open() && hit(s_vp_title, p, 12)) vp_show(false, 0);  // the "Volume" title: closes it
    } else if (mode == D_VOL) {
        if (v_now != v_begin) send_volume(sl == -1 ? "" : s_sl[sl].room, v_now);   // never just for a touch
        ui_detent_end();   // the 1 % clicks stop with the finger; no Music up / down any more (owner, 17 Dec 1:04 PM)
        pill_held(sl == -1 ? &s_vsl : &s_sl[sl], false);
        s_vol_held = false;
    } else if (mode == D_RING) {
        if (v_now != v_begin) s_vol_final = v_now;   // never just for a touch; music_tick sends it once nothing is in flight
        use_log("ring hold: %d -> %d, %s", v_begin, v_now, v_now != v_begin ? "sent" : "no change");
        ui_detent_end();
        ring_hold(false, v_now);
        s_vol_held = false;
    } else if (mode == D_PAGE) {
        float v = ui_drag_velocity(&gx);
        go_page(ui_carousel_target(s_off, v, start_page, PAGES, PAGE_W), v);   // the shared carousel's choice
    } else if (mode == D_VPCLOSE) {
        float v = ui_drag_velocity(&gx);
        vp_show(!ui_drag_past_half(s_vp_x, v, PAGE_W), v);
    } else if (mode == D_VPDOWN) {
        vp_pull_end(p.y - p0.y, ui_drag_velocity(&gy));
    } else if (mode == D_SHEET) {
        nav_music_sheet(2, p.y - p0.y, ui_drag_velocity(&gy));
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

static void pic_keep(uint16_t **px, lv_image_dsc_t *d, uint32_t key, int n)   // off the screen, into the cache
{
    if (!*px) return;
    lv_image_cache_drop(d);
    if (key) pc_put(key, n, *px);
    else heap_caps_free(*px);   // a stand-in (pend_art): not that song's picture
    *px = NULL;
}

// a music card's thumbnail in the chat: each card owns a copy, freed with it
typedef struct { char id[16]; uint16_t *px; lv_image_dsc_t dsc; } cardpic_t;
static lv_obj_t *s_card_img[4];
// the chat's newest music card (below, by music_card_create), followed by music_tick
#define MC_H      120
#define MC_INSET  14
#define MC_COVER  CARD_N
#define MC_GAP    16
#define MC_BTN    52
#define MC_BAR    4
#define MC_DOT    9
#define MC_W      386
static struct {
    lv_obj_t *card, *img, *btn_l, *bar, *fill;
    char room[40];
    bool playing;
    int pos, dur;
    int64_t at, drawn;
} s_mc;
static void mc_follow(void);
static void mc_bar(void);
static void card_img_deleted(lv_event_t *e)
{
    lv_obj_t *img = lv_event_get_target(e);
    cardpic_t *cp = lv_event_get_user_data(e);
    for (int i = 0; i < 4; i++) if (s_card_img[i] == img) s_card_img[i] = NULL;
    if (cp) { if (cp->px) { lv_image_cache_drop(&cp->dsc); heap_caps_free(cp->px); } heap_caps_free(cp); }
}

// Recent covers held: THUMB_SLOTS at most, for the cards from s_rec_from (13 Dec)
static bool thumb_in_view(const char *id)
{
    for (int i = s_rec_from; i < s_rec_from + THUMB_SLOTS && i < s_d->nrec; i++)
        if (*id && !strcmp(s_d->rec[i].art, id)) return true;
    return false;
}
static int thumb_slot(void)   // a free slot, else one holding an off-screen card's cover; -1: none
{
    for (int k = 0; k < THUMB_SLOTS; k++) if (!s_thumb[k].px) return k;
    for (int k = 0; k < THUMB_SLOTS; k++) if (!thumb_in_view(s_thumb[k].id)) return k;
    return -1;
}
static void thumb_forget(const char *id)   // the worker asks for it again when it's wanted
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (int k = 0; k < WANT_THUMBS; k++) if (!strcmp(s_have_thumb[k], id)) s_have_thumb[k][0] = 0;
    xSemaphoreGive(s_mu);
}
// which Recent cards are on screen: the covers wanted start a card above the top one
static void rec_follow_scroll(void)
{
    int from = 0;
    if (s_open && lv_obj_get_child_count(s_rec_list) > 2) {
        int y0 = lv_obj_get_y(lv_obj_get_child(s_rec_list, 2));   // the first card, under the title
        int top = (lv_obj_get_scroll_y(s_rec_list) - y0) / (UI_CARD_H + UI_CARD_GAP);
        from = top > 1 ? top - 1 : 0;
        if (from > MAX_REC - THUMB_SLOTS) from = MAX_REC - THUMB_SLOTS;
    }
    s_rec_from = from;
}

// Now playing's cover (and the gradient from its colours); the one it replaces goes to the cache
static bool s_map_playing;   // this visit's "music playing" map was logged (26 Dec: what PSRAM looks like as it plays)
static void art_show(uint16_t *px, uint32_t key, const char *id)
{
    lv_image_set_src(s_art, NULL);
    s_cfix_shown = 0;   // (the boot block's cover, if it showed, is off the glass: it stays in its block)
    pic_keep(&s_artpic.px, &s_artpic.dsc, s_artpic.key, ART_N);   // the last track's: kept
    s_artpic.key = key;
    s_artpic.px = px;
    snprintf(s_artpic.id, sizeof(s_artpic.id), "%s", id);
    s_artpic.dsc = dsc_for(px, ART_N);
    lv_image_set_src(s_art, &s_artpic.dsc);
    hide(s_art, false);
    if (s_open && !ui_meas_busy()) ui_meas_for("music art", 400);   // a new cover and its gradient (tear meter, 27 Dec)
    s_bg_have = true;
    backdrop_tint(s_artpic.px, ART_N);   // its colours: the gradient behind every page
    if (key && s_open && !s_map_playing && s_d && playing_now()) { s_map_playing = true; mem_map("music playing"); }
}

// a tapped Recent's cover on Now playing at once: its 92 px card cover, made 176 here (a copy, so
// the card's slot can go); the real 176 replaces it when the speakers report the song. Key 0: a
// stand-in, never kept in the cache as that picture.
static void pend_art(const char *art)
{
    for (int k = 0; k < THUMB_SLOTS; k++) {
        if (!s_thumb[k].px || !*art || strcmp(s_thumb[k].id, art)) continue;
        uint16_t *px = heap_caps_malloc(ART_N * ART_N * 2, MALLOC_CAP_SPIRAM);
        if (!px) return;
        music_scale565(s_thumb[k].px, THUMB_N, px, ART_N);
        art_show(px, 0, "");
        return;
    }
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
                cp->px = heap_caps_malloc(CARD_N * CARD_N * 2, MALLOC_CAP_SPIRAM);
                if (!cp->px) continue;
                memcpy(cp->px, p.px, CARD_N * CARD_N * 2);
                cp->dsc = dsc_for(cp->px, CARD_N);
                lv_image_set_src(img, &cp->dsc);
                used = true;
            }
            (void)used;
            heap_caps_free(p.px);
            continue;
        }
        if (!s_panel || !s_open) {   // closed meanwhile: the playing song's cover into the boot block, the rest go
            if (p.n == ART_N && p.key && s_cfix) { memcpy(s_cfix, p.px, ART_N * ART_N * 2); s_cfix_key = p.key; }
            heap_caps_free(p.px);
            continue;
        }
        if (p.n == ART_N) {
            art_show(p.px, p.key, p.id);
            if (s_open_us && p.key) {
                use_log("music cover: %d ms from open, source %s", (int)((esp_timer_get_time() - s_open_us) / 1000),
                        p.src == PIC_KEPT ? "kept" : p.src == PIC_CARD ? "card" : "bridge");
                s_open_us = 0;
            }
        } else {   // a Recent cover: into a free slot, else one whose card is off screen
            int k = thumb_slot();
            if (k < 0) {   // every held cover is on screen: this one waits (asked again when it scrolls in)
                thumb_forget(p.id);
                heap_caps_free(p.px);
                continue;
            }
            if (s_thumb[k].px) thumb_forget(s_thumb[k].id);   // off screen: asked for again if it comes back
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
// Frame times during real swipes, in the log (ui_fps times a fed-in swipe; this times yours):
// "swipe: 41 frames, every 22 ms, slowest 38 ms, 3 over 25 ms"
static struct { int n; int64_t sum, max, *last; } s_fold_log;
static void swipe_frames(lv_event_t *e)
{
    (void)e;
    static int64_t last, sum, worst;
    static int n, slow;
    int64_t t = esp_timer_get_time();
    {   // the tear meter's movements (27 Dec): the Volume panel's slide or fold, else a page swipe
        static bool vol_was, page_was;
        bool vol = s_open && (s_vp_folding || gp_spring_running(&s_vp_x) || gp_spring_running(&s_vp_y));
        ui_meas_track(&vol_was, vol, "music volume page");
        ui_meas_track(&page_was, s_open && !vol && !s_vg_on && music_moving(), "music page");
    }
    if (s_vg_on && s_vg_dir == 0) vg_frame(t);   // the volume screen up: its slide frames
    if (s_vp_folding) {   // timed apart: "vol fold: 14 frames, avg 18 ms, max 24 ms"
        static int64_t fl, fsum, fmax;
        static int fn;
        if (fl && t - fl < 200000) { int64_t d = t - fl; fsum += d; fn++; if (d > fmax) fmax = d; }
        else if (!fl) fsum = fmax = fn = 0;
        fl = t;
        s_fold_log.n = fn; s_fold_log.sum = fsum; s_fold_log.max = fmax; s_fold_log.last = &fl;
        return;
    }
    if (s_fold_log.last && *s_fold_log.last) {
        if (s_fold_log.n) ESP_LOGI(TAG, "vol fold: %d frames, avg %d ms, max %d ms", s_fold_log.n,
                                   (int)(s_fold_log.sum / s_fold_log.n / 1000), (int)(s_fold_log.max / 1000));
        *s_fold_log.last = 0;
    }
    if (s_open && music_moving() && !s_vg_on) {   // a page swipe (a ring hold is timed by the volume screen's line)
        if (last && t - last < 200000) {
            int64_t d = t - last;
            sum += d; n++;
            if (d > worst) worst = d;
            if (d > 25000) slow++;
        }
        last = t;
        return;
    }
    if (n >= 5) BENCH_LOG("swipe: %d frames, every %d ms, slowest %d ms, %d over 25 ms", n, (int)(sum / n / 1000),
                          (int)(worst / 1000), slow);   // battery.log too: one line a swipe
    last = sum = worst = 0;
    n = slow = 0;
}

void music_build(lv_obj_t *panel)
{
    lv_display_add_event_cb(lv_display_get_default(), swipe_frames, LV_EVENT_REFR_READY, NULL);
    s_panel = panel;
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x000000), 0);
    // the cover's colours as a gradient behind every page: it stays put while the pages slide over
    // it (owner 11 Dec 11:26, 12:59); the Volume panel has its own
    glow_init(panel, 0);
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
    build_now(s_page[PG_NOW]);
    build_ctrl(s_page[PG_CTRL]);
    s_rec_list = list_page(s_page[PG_RECENT], "Recent", "", &s_rec_sub);
    ui_meas_scroll(s_rec_list, "music recent scroll");   // tear meter (27 Dec)
    // page dots at the bottom
    s_dots = ui_dots_create(panel, PAGES);   // the shared dots (ui_pager)
    build_vp(panel);   // over the pages and the dots
    pick_build(panel);   // the Speakers sheet, over that
    btn_build(panel);    // the side buttons' pill, over everything
    s_cur = PG_NOW;
    strip_apply(NULL, -PAGE_W * PG_NOW);
    dots_show();
    now_fill();
    ctrl_fill();
    spk_fill();
    backdrop_tint(NULL, 0);   // the default until a cover comes
}

static lv_image_dsc_t s_cfix_dsc;
static void cover_from_block(void)   // Music opening (display lock held): its cover at once if the block has this song's
{
    static char art[SP_ART_URL];   // (UI task only)
    s_cfix_shown = 0;
    if (!s_cfix || !s_cfix_key) return;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(art, sizeof(art), "%s", s_d->now.art);
    xSemaphoreGive(s_mu);
    if (!art[0] || music_pic_key(art) != s_cfix_key) return;   // another song now: its own cover comes (card or bridge)
    s_cfix_dsc = dsc_for(s_cfix, ART_N);
    lv_image_set_src(s_art, &s_cfix_dsc);
    hide(s_art, false);
    s_bg_have = true;
    backdrop_tint(s_cfix, ART_N);
    s_cfix_shown = s_cfix_key;
    use_log("music cover: %d ms from open, source kept", (int)((esp_timer_get_time() - s_open_us) / 1000));
    s_open_us = 0;
}

void music_shown(void)
{
    audio_click_warm();   // its taps' clacks play at once
    s_snz.on = false;   // opened by hand: home again while it plays
    if (!ui_backdrop_ready(&s_bd)) backdrop_tint(NULL, 0);   // the bands again (freed on close), till the cover comes
    gp_spring_stop(&s_off);
    s_cur = PG_NOW;   // it always opens on Now playing
    strip_apply(NULL, -PAGE_W * PG_NOW);
    dots_show();
    lv_obj_scroll_to_y(s_rec_list, 0, LV_ANIM_OFF);
    lv_obj_scroll_to_y(s_spk_list, 0, LV_ANIM_OFF);
    vp_hide_now();   // the Volume panel starts closed
    pick_show(false);   // and the Speakers sheet
    post_job(J_LIMITS, NULL, NULL);   // the rooms' limits, fresh from the Mac: on the worker, never holding the open up
    s_open = true;
    s_have_art[0] = 0;   // pictures were freed when it closed
    s_art_retry = 0;
    s_open_us = esp_timer_get_time();
    cover_from_block();   // the playing song's cover on the first frame, from the boot block
    for (int i = 0; i < WANT_THUMBS; i++) { s_have_thumb[i][0] = 0; s_thumb_retry[i] = 0; }
    s_rec_from = 0;   // the list opens at the top
    if (!s_drag_timer) s_drag_timer = lv_timer_create(drag_tick, 15, NULL);
    post_job(J_STATE, NULL, NULL);
    post_job(J_RECENTS, NULL, NULL);
    use_log("music open: PSRAM free %u KB, largest %u", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    s_map_playing = false;
    mem_map("music open");   // its pictures set up; the "music playing" one comes with the first cover as it plays
}

void music_hidden(void)
{
    if (!s_open) return;
    if (s_d && home_wanted()) {   // you left it while it was home (drawer, chat, an app): snoozed
        char w[sizeof(s_snz.what)];
        snooze_what(w, sizeof(w));
        music_snooze_start(&s_snz, playing_now(), w);
        s_as_home = false;
        ESP_LOGI(TAG, "you left Music: the pal is home till new music plays (%s)", w);
    }
    s_open = false;
    if (s_ring_held) ring_hold(false, 0);   // a hold ends with Music: no more volume from it
    vg_drop();   // the volume screen's block back at once
    s_vol_held = false;
    s_finger_down = false;   // its timer stops here: no finger is left "down" for next time
    vp_open_flag = false;
    if (s_drag_timer) { lv_timer_delete(s_drag_timer); s_drag_timer = NULL; }
    // the thumbnails back to PSRAM (Pals and the chat's backdrop need it); the art is kept
    size_t before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    lv_image_set_src(s_art, NULL);
    hide(s_art, true);
    // the playing song's cover into the boot block (never freed, never in the way); its own copy goes (27 Dec 16:56:
    // Music, a clip and Gallery in a row took PSRAM's largest piece to 32 KB, then a freeze)
    if (s_artpic.px && s_artpic.key && s_cfix) { memcpy(s_cfix, s_artpic.px, ART_N * ART_N * 2); s_cfix_key = s_artpic.key; }
    pic_free(&s_artpic.px, &s_artpic.dsc);
    lv_image_cache_drop(&s_cfix_dsc);
    s_cfix_shown = 0;
    s_open_us = 0;
    s_bg_have = false;
    bands_free();   // made again when it opens
    ring_cache_free();   // the ring's cached picture too (~27 KB)
    s_rc_logged = false;
    // closed: every other picture and the kept JPEGs go, whatever the room (27 Dec 16:56; the playing cover is in the
    // boot block, the others come back from the card copy)
    pc_only(0);
    jpg_drop();
    for (int r = 0; r < MAX_REC; r++) if (s_rec_img[r]) lv_image_set_src(s_rec_img[r], NULL);
    for (int k = 0; k < THUMB_SLOTS; k++) pic_free(&s_thumb[k].px, &s_thumb[k].dsc);
    ESP_LOGI(TAG, "closed: pictures freed, the cover in its block; PSRAM free %u KB -> %u KB (largest %u KB)",
             (unsigned)(before / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}

// Perf runs (13 Dec): a page or the Volume panel shown as a swipe or a tap would, with no
// touch sent (a mis-aimed tap in Music could play something). Display lock held.
bool music_perf_show(const char *what)
{
    if (!s_open || !s_panel) return false;
    if (!strncmp(what, "musicpage ", 10)) { go_page(atoi(what + 10), 0); return true; }
    if (!strncmp(what, "musicsheet ", 11)) { pick_show(atoi(what + 11) != 0); return true; }   // perf_run: the Speakers sheet
    if (!strcmp(what, "musicvol 1") || !strcmp(what, "musicvol 0")) {
        bool on = what[9] == '1';
        if (on != vp_open()) vp_show(on, 0);
        return true;
    }
    return false;
}

bool music_is_home(void) { return s_open && s_as_home; }

static bool home_wanted(void);
bool music_wants_home(void) { return s_d && s_open && (s_as_home || home_wanted()); }
bool music_off_now(void) { return s_open && (s_cur != PG_NOW || vp_open()); }
void music_to_now(void)   // display lock held
{
    if (!s_open) return;
    if (vp_open()) vp_hide_now();   // idle: straight back to Now playing, no fold
    pick_show(false);
    if (s_cur != PG_NOW) go_page(PG_NOW, 0);
    s_as_home = true;
    ESP_LOGI(TAG, "idle with Sonos playing: back to Now playing (Music stays open)");
}

static bool home_wanted(void);
// The screen dims while Sonos plays: whatever's up (another Music page, the Volume panel, another
// app, the drawer, an idle chat) goes back to Now playing, and it dozes there (owner, 11 Dec 12:38).
// Called by main.c's screen timeout, display lock not held.
bool music_doze(void)
{
    if (!s_d || talk_busy() || !(s_open ? home_wanted() : home_open_wanted())) return false;   // closed: opens only for music playing
    nav_close_sheets();
    if (s_open) {
        bsp_display_lock(-1);
        if (vp_open()) vp_hide_now();
        if (s_cur != PG_NOW) go_page(PG_NOW, 0);
        bsp_display_unlock();
    } else {
        nav_open_music();   // opens on Now playing, over any other app
    }
    s_as_home = true;
    ESP_LOGI(TAG, "dimmed with Sonos playing: Now playing");
    return true;
}

void music_drop_pictures(void) { if (!s_open) pc_only(0); }   // keys are never 0: all of them

static void snooze_what(char *w, size_t n)   // the music by its room and playlist/album/station
{
    snprintf(w, n, "%.39s|%.70s", s_d->now.room, *s_d->now.container ? s_d->now.container : s_d->now.title);
}
static bool playing_now(void) { return s_d->any_playing || !strcmp(s_d->now.state, "playing"); }
// The Watch face's Now playing card (home_watch.c): only while something plays; the title and the room
bool music_now_playing(char *title, size_t tn, char *room, size_t rn)
{
    if (!s_d || !s_mu) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool on = playing_now();
    if (on) {
        snprintf(title, tn, "%s", s_d->now.title);
        snprintf(room, rn, "%s", s_d->now.room);
    }
    xSemaphoreGive(s_mu);
    return on;
}
static void snooze_check(void)   // after each fresh answer
{
    char w[sizeof(s_snz.what)];
    snooze_what(w, sizeof(w));
    if (music_snooze_update(&s_snz, playing_now(), w)) ESP_LOGI(TAG, "new music (%s): Now playing is home again", w);
}
// Opening Music as home takes music PLAYING right now (owner, 13 Dec 10:14 PM: "music is still
// loading by default, though nothing is playing"): a group paused hours ago read as "paused" at
// boot started the 5 paused minutes then, so every boot, flash or failed poll opened Music for
// 5 minutes. Paused only keeps it up once it's open (home_wanted).
static bool home_open_wanted(void)
{
    const mnow_t *n = &s_d->now;
    bool others = false;   // a room outside the chosen group playing music
    for (int i = 0; i < s_d->nr; i++) if (s_d->rooms[i].playing && !s_d->rooms[i].selected) others = true;
    const char *why;
    bool open = music_home_open(n->state, n->transport, others, s_snz.on, &why);
    static char last[96];
    char now[96];
    snprintf(now, sizeof(now), "%.30s %.9s %.15s %d", n->room, n->state, n->transport, open);
    if (strcmp(now, last)) {   // once per change, not every pass
        snprintf(last, sizeof(last), "%s", now);
        ESP_LOGI(TAG, "home check: %s state=%s uri=%s -> %s (%s)", *n->room ? n->room : "?", *n->state ? n->state : "?",
                 *n->scheme ? n->scheme : "?", open ? "open" : "skip", why);
    }
    return open;
}
static char s_prev_state[10];   // the last state seen (not empty): did it go playing -> paused here?
static bool home_wanted(void)   // staying: the chosen group playing (or paused < 5 min), or any room playing
{
    if (s_snz.on) return false;   // you left it: the pal is home till something new plays
    int64_t paused = s_paused_since < 0 ? -1 : now_ms() - s_paused_since;
    return music_home_is_music(s_d->now.state, paused) || s_d->any_playing;
}

// the chosen group is idle but another room plays: the keychain follows that one (owner, 11 Dec
// 11:43), unless you're using it (you may have just picked the idle room to start something)
static void follow_playing(void)
{
    static int64_t at;
    if (!s_d->any_playing || app_idle_ms() < 30000 || now_ms() - at < 10000) return;
    bool pl[MAX_ROOMS], ld[MAX_ROOMS], se[MAX_ROOMS];
    for (int i = 0; i < s_d->nr; i++) { pl[i] = s_d->rooms[i].playing; ld[i] = !*s_d->rooms[i].with; se[i] = s_d->rooms[i].selected; }
    int k = music_pick_playing(pl, ld, se, s_d->nr);
    if (k < 0) return;
    at = now_ms();
    ESP_LOGI(TAG, "home: %s is playing, the keychain follows it", s_d->rooms[k].name);
    post_job(J_ROOM, "select", s_d->rooms[k].name);
}

// ---- The swipe bench (only in the bench build, CONFIG_PUFFS_MUSIC_BENCH): Now playing <-> Controls, moved by the
// same settle a swipe ends in, BENCH_TRIPS times each way, on the gradient three times: the ring drawn live, the ring
// left out while moving, the ring from its cached picture; every frame timed. It touches nothing: no finger is fed
// in, so the ring, the chip, the volume and the transport can't be reached, and it calls no speaker. It starts once,
// 10 s after Music opens with nobody touching it, or again when the Mac says so ("ok bench" in its /batlog answer) at
// the next such quiet spell (10-15 s after the last touch); a real touch, or Music left, stops it and puts Now
// playing back.
#ifdef CONFIG_PUFFS_MUSIC_BENCH
#define BENCH_TRIPS    8        // three runs of 8 round trips (~10 s each) fit before the 60 s doze
#define BENCH_RUNS     3        // the ring live; the ring left out while moving; the ring cached
#define BENCH_STEP_MS  600      // one settle and a breath before the next
#define BENCH_IDLE_MS  10000
#define BENCH_LATE_MS  15000    // no later: the three runs (~31 s) end before the 60 s doze
static struct {
    bool armed, done_auto, running;
    int phase, step;           // which run (s_bn_name)
    int64_t next, t_last, t0;  // µs
    int frames, render_max;
    int64_t moving_us, render_us, t_rs;
    uint32_t cpu0[2], wall0;   // the LVGL task's and the draw thread's run time at the run's start, µs
} s_bn;

static const char *const s_bn_name[BENCH_RUNS] = { "gradient", "gradient, no ring while moving", "gradient, ring cached" };

// CPU time of the LVGL task (layout, events) and LVGL's draw thread ("swdraw": the painting), from FreeRTOS's run-time
// counters; what's left of the wall time is mostly waiting for the panel to take the strips
static uint32_t bench_cpu(uint32_t out[2])
{
    TaskStatus_t *ts = heap_caps_malloc(48 * sizeof(TaskStatus_t), MALLOC_CAP_SPIRAM);
    configRUN_TIME_COUNTER_TYPE total = 0;
    out[0] = out[1] = 0;
    if (!ts) return 0;
    UBaseType_t n = uxTaskGetSystemState(ts, 48, &total);
    for (UBaseType_t i = 0; i < n; i++) {
        if (!strcmp(ts[i].pcTaskName, "lvgl")) out[0] = (uint32_t)ts[i].ulRunTimeCounter;
        else if (!strcmp(ts[i].pcTaskName, "swdraw")) out[1] = (uint32_t)ts[i].ulRunTimeCounter;
    }
    heap_caps_free(ts);
    return (uint32_t)total;
}

static void bench_frame_cb(lv_event_t *e)   // the display's frames, timed while the strip moves
{
    if (!s_bn.running) return;
    int64_t t = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { s_bn.t_rs = t; return; }
    bool moving = gp_spring_running(&s_off);
    if (moving && s_bn.t_last) {
        s_bn.moving_us += t - s_bn.t_last;
        s_bn.frames++;
        int r = (int)(t - s_bn.t_rs);
        s_bn.render_us += r;
        if (r > s_bn.render_max) s_bn.render_max = r;
    }
    s_bn.t_last = moving ? t : 0;
}

static void bench_phase_start(void)
{
    s_bench_ring_live = s_bn.phase == 0;
    s_bench_no_ring = s_bn.phase == 1;
    if (s_ring) lv_obj_invalidate(s_ring);
    s_bn.frames = s_bn.render_max = 0;
    s_bn.moving_us = s_bn.render_us = s_bn.t_last = 0;
    s_bn.step = 0;
    s_bn.next = esp_timer_get_time() + 800 * 1000;   // a breath before the first move
}

static void bench_stop(const char *why)
{
    s_bn.running = false;
    s_bench_no_ring = false;
    s_bench_ring_live = false;
    if (s_ring) lv_obj_invalidate(s_ring);
    go_page(PG_NOW, 0);
    BENCH_LOG("bench: %s", why);
}

static void bench_poll(void)   // music_tick, display lock held
{
    static bool hooked;
    int64_t now = esp_timer_get_time();
    uint32_t idle = lv_display_get_inactive_time(NULL);
    if (!s_bn.running) {
        bool calm = s_open && nav_music_on_top() && s_cur == PG_NOW && !vp_open() && !pick_open() && !s_ring_held &&
                    !gp_spring_running(&s_off);
        bool go = (s_bn.armed || !s_bn.done_auto) && idle >= BENCH_IDLE_MS && idle <= BENCH_LATE_MS;
        if (!calm || !go) return;
        if (!hooked) {
            lv_display_add_event_cb(lv_display_get_default(), bench_frame_cb, LV_EVENT_RENDER_START, NULL);
            lv_display_add_event_cb(lv_display_get_default(), bench_frame_cb, LV_EVENT_RENDER_READY, NULL);
            hooked = true;
        }
        BENCH_LOG("bench: start (%s), %d trips each way per run", s_bn.armed ? "asked by the Mac" : "10 s idle", BENCH_TRIPS);
        s_bn.armed = false;
        s_bn.done_auto = true;
        s_bn.running = true;
        s_bn.t0 = now;
        s_bn.phase = 0;
        bench_phase_start();
        return;
    }
    if (ui_fps_real_press_at() > s_bn.t0 || !s_open || !nav_music_on_top()) { bench_stop("stopped: a touch, or Music left"); return; }
    if (now < s_bn.next) return;
    if (s_bn.step == 0) s_bn.wall0 = bench_cpu(s_bn.cpu0);
    if (s_bench_no_ring && s_ring) lv_obj_invalidate(s_ring);   // drawn again where the last move ended
    if (s_bn.step < 2 * BENCH_TRIPS) {
        go_page(s_bn.step % 2 ? PG_NOW : PG_CTRL, 0);   // the settle a swipe ends in
        s_bn.step++;
        s_bn.next = now + BENCH_STEP_MS * 1000;
        return;
    }
    uint32_t cpu[2], wall = bench_cpu(cpu) - s_bn.wall0;
    BENCH_LOG("bench %s: %d frames in %d ms moving (%.1f fps), render avg %d ms, max %d ms",
              s_bn_name[s_bn.phase], s_bn.frames, (int)(s_bn.moving_us / 1000),
              s_bn.moving_us ? s_bn.frames * 1e6f / (float)s_bn.moving_us : 0.0f,
              s_bn.frames ? (int)(s_bn.render_us / s_bn.frames / 1000) : 0, s_bn.render_max / 1000);
    BENCH_LOG("bench %s: CPU over %u ms: lvgl %u ms, swdraw %u ms", s_bn_name[s_bn.phase], (unsigned)(wall / 1000),
              (unsigned)((cpu[0] - s_bn.cpu0[0]) / 1000), (unsigned)((cpu[1] - s_bn.cpu0[1]) / 1000));
    if (++s_bn.phase < BENCH_RUNS) { bench_phase_start(); return; }
    bench_stop("done");
}
#endif
void music_bench_arm(void)   // the Mac asked ("ok bench"): runs when Music is up and idle (the bench build only)
{
#ifdef CONFIG_PUFFS_MUSIC_BENCH
    s_bn.armed = true;
    BENCH_LOG("bench: armed by the Mac");
#endif
}

void music_tick(void)
{
    if (!s_d) return;
    // dark (on battery: black but for the green dot, even with Sonos playing; owner, 11 Dec 1:22):
    // Music neither opens, moves nor redraws, so nothing lights or wakes the screen. The worker
    // keeps listening; waking catches up (music_on_wake, and the doze already left Now playing up).
    if (app_screen_dark()) return;
    // home is Now playing while Sonos plays (mockup v5): waking, the idle return and leaving
    // any app all land on home, and home opens Music; stopped or paused 5 min: the pal again
    // dozing too: the dimmed screen is Now playing, not the sleeping pal (owner, 11 Dec 11:43)
    bool home = nav_on_home();
    s_home_idle = home && !s_open;
    if (s_snz.on) s_want_open = false;   // waking doesn't bring it back either
    if (s_want_open || (home && !talk_busy() && home_open_wanted())) {
        bool asked = s_want_open;
        s_want_open = false;
        if (home && !talk_busy() && (!asked || home_open_wanted())) {   // a wake's "playing" checked the same way
            if (!asked) ESP_LOGI(TAG, "home: Sonos is playing, Now playing is home");
            nav_open_music();
            s_as_home = true;
        }
    } else if (s_open && s_as_home && !home_wanted() && *s_d->now.state && app_idle_ms() > 30000) {   // not under a finger
        ESP_LOGI(TAG, "home: Sonos %s, back to the pal", s_d->now.state);
        s_as_home = false;
        nav_home();
    }
    if (s_open && home_wanted()) s_as_home = true;   // opened by hand while it plays: home all the same
    if (s_d->nr) follow_playing();
    // mid-swipe or mid-drag nothing is rebuilt (the Recent cards, the bands, the pages' text): it
    // waits for the finger to lift and the spring to settle, so no frame of the swipe pays for it
    // (owner's test sheet #74, 12 Dec: "still a bit jerky")
    if (s_vg_on && (!s_open || !nav_music_on_top())) {   // a call or an alert over Music: the block back now
        bsp_display_lock(-1);
        if (s_vg_on) vg_drop();
        bsp_display_unlock();
    }
    if (s_vol_final >= 0 && !vol_in_flight()) {   // a held ring's last value: always sent, after the one on its way
        bsp_display_lock(-1);   // with drag_tick's sends (the LVGL task), one counter
        if (s_vol_final >= 0) send_volume("", s_vol_final);
        s_vol_final = -1;
        bsp_display_unlock();
    }
#ifdef CONFIG_PUFFS_MUSIC_BENCH
    if (s_panel) { bsp_display_lock(-1); bench_poll(); bsp_display_unlock(); }   // the bench build's swipe bench
#endif
    if (s_panel && s_open && music_moving()) return;
    bsp_display_lock(-1);
    if (s_panel && s_open) ring_cache_warm();   // the ring's picture, made again once the volume stands still
    if (s_panel) rec_follow_scroll();
    take_pics();
    if (s_panel && s_open) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        bool fn = s_d->fresh_now, fr = s_d->fresh_rec;
        s_d->fresh_now = s_d->fresh_rec = false;
        xSemaphoreGive(s_mu);
        if (s_pend.on && (s_play_res || now_ms() - s_pend.t0 > PEND_MAX_MS)) {   // the speakers answered
            ESP_LOGI(TAG, "recent: tap->%s %d ms", s_play_res > 0 ? "playing" : s_play_res < 0 ? "couldn't" : "no answer",
                     (int)(now_ms() - s_pend.t0));
            s_pend.on = false;   // the speakers' own state from here (or the error line)
            fn = true;
        }
        if (fn) {
            s_paused_since = music_paused_since(s_paused_since, s_prev_state, s_d->now.state, now_ms());
            if (*s_d->now.state) snprintf(s_prev_state, sizeof(s_prev_state), "%s", s_d->now.state);
            snooze_check();
            now_fill();
            ctrl_fill();
            if (vp_open() && !s_vol_held) vp_refresh();
            spk_fill();   // in place always; it re-sorts or rebuilds only when that's safe
            mc_follow();   // the chat's newest music card
            if (!*s_d->now.art && !s_pend.on) {
                hide(s_art, true);
                if (s_bg_have) { s_bg_have = false; backdrop_tint(NULL, 0); }
            }
        }
        if (fr && !(s_cur == PG_RECENT && lv_obj_get_scroll_y(s_rec_list) > 0)) rec_fill();
        else if (fr) s_d->fresh_rec = true;   // not while you're scrolled into it
    }
    else if (s_d->fresh_now) {   // closed: the paused clock still runs (home routing)
        s_d->fresh_now = false;
        s_paused_since = music_paused_since(s_paused_since, s_prev_state, s_d->now.state, now_ms());
            if (*s_d->now.state) snprintf(s_prev_state, sizeof(s_prev_state), "%s", s_d->now.state);
        snooze_check();
        mc_follow();   // the chat's newest music card (pause, skip)
    }
    if (s_mc.card && s_mc.playing && now_ms() - s_mc.drawn > 1000) mc_bar();   // its progress, once a second
    bsp_display_unlock();
}

void music_on_wake(void)
{
    post_job(J_WAKE, NULL, NULL);
}

// ------------------------------------------------------------------ the chat's card
bool music_card_json(const char *json) { return json && strstr(json, "\"music\"") != NULL; }

// The chat's music card (16 Dec, mockup spotify-card.png): a 120 px ui_card. A 92 px cover, the
// song (Semibold 24, scrolling when long), the artist, a service dot and "Spotify · Bedroom + 5", a
// thin progress line, and a 52 px play/pause that toggles the group. A tap elsewhere opens Now
// playing. The newest card follows the speakers in place (pause, skip); older ones stay as they were.
static uint32_t mc_dot_col(const char *svc)
{
    return !strcmp(svc, "Spotify") ? COL_SPOTIFY_DOT : !strcmp(svc, "Apple Music") ? COL_APPLE : COL_GREY;
}
static void card_cb(lv_event_t *e)
{
    (void)e;
    if (s_swiped) return;
    nav_open_music();
    if (s_open && s_cur != PG_NOW) go_page(PG_NOW, 0);   // the card is the song: Now playing
}
static void mc_deleted(lv_event_t *e)
{
    if (lv_event_get_target(e) == s_mc.card) memset(&s_mc, 0, sizeof(s_mc));
}
static void mc_btn_deleted(lv_event_t *e) { heap_caps_free(lv_event_get_user_data(e)); }
static void mc_bar(void)   // the progress line, from the last word and the clock while it plays
{
    if (!s_mc.bar || s_mc.dur <= 0) { hide(s_mc.bar, true); return; }
    hide(s_mc.bar, false);
    int64_t p = (int64_t)s_mc.pos * 1000 + (s_mc.playing ? now_ms() - s_mc.at : 0);
    int w = lv_obj_get_width(s_mc.bar);
    if (w <= 0) w = lv_obj_get_style_width(s_mc.bar, 0);
    int fw = music_progress_px(p, (int64_t)s_mc.dur * 1000, w);
    if (lv_obj_get_style_width(s_mc.fill, 0) != fw) lv_obj_set_width(s_mc.fill, fw);
    s_mc.drawn = now_ms();
}
static void mc_btn_cb(lv_event_t *e)   // play/pause: the card's group, right here
{
    const char *room = lv_event_get_user_data(e);
    lv_obj_t *b = lv_event_get_target(e);
    if (s_mc.card && lv_obj_get_parent(b) == s_mc.card) {   // the live card: flips at once, the speakers confirm
        s_mc.playing = !s_mc.playing;
        set_text(s_mc.btn_l, s_mc.playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
        s_mc.at = now_ms();
    }
    if (room && *room && strncmp(room, s_d->now.room, sizeof(s_d->now.room))) post_job(J_ROOM, "select", room);   // its group, not another
    post_job(J_ACT, "toggle", NULL);
}
static void mc_follow(void)   // display lock held: the newest card follows the speakers (pause, skip)
{
    const mnow_t *n = &s_d->now;
    if (!s_mc.card || !n->ok || (*s_mc.room && strcmp(s_mc.room, n->room))) return;
    s_mc.playing = !strcmp(n->state, "playing");
    set_text(s_mc.btn_l, s_mc.playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    if (*n->title && strcmp(lv_label_get_text(ui_card_main_label(s_mc.card)), n->title)) {
        set_text(ui_card_main_label(s_mc.card), n->title);
        if (n->dur <= 0) s_mc.dur = 0;   // a new song and no length for it: no stale line
    }
    set_text(ui_card_sub_label(s_mc.card), n->artist);
    hide(ui_card_sub_label(s_mc.card), !*n->artist);
    if (n->dur > 0) { s_mc.pos = n->pos; s_mc.dur = n->dur; s_mc.at = now_ms(); }
    mc_bar();
    cardpic_t *cp = s_mc.img ? lv_obj_get_user_data(s_mc.img) : NULL;
    if (cp && *n->art && strlen(n->art) < sizeof(cp->id) && strcmp(cp->id, n->art)) {   // a new song: its cover
        if (cp->px) { lv_image_set_src(s_mc.img, NULL); lv_image_cache_drop(&cp->dsc); heap_caps_free(cp->px); cp->px = NULL; }
        snprintf(cp->id, sizeof(cp->id), "%s", n->art);
        post_job(J_CARD, NULL, n->art);
    }
}

lv_obj_t *music_card_create(lv_obj_t *parent, const char *json)
{
    cJSON *j = cJSON_Parse(json);
    if (!j || !JS(j, "music")) { cJSON_Delete(j); return NULL; }
#define JSTR(k, d) (cJSON_IsString(JS(j, k)) ? JS(j, k)->valuestring : (d))
    const char *title = JSTR("title", "Music"), *art = JSTR("art", ""), *room = JSTR("room", "");
    const char *artist = JSTR("artist", JSTR("line", ""));   // "line": a card saved before 16 Dec
    const char *svc = JSTR("svc", ""), *rooms = JSTR("rooms", *room ? room : "Sonos");
    bool playing = !strcmp(JSTR("state", ""), "playing");
    lv_obj_t *c = ui_card_create(parent, MC_W);
    ui_card_set_height(c, MC_H);
    ui_card_set_lead(c, MC_INSET + MC_COVER + MC_GAP);
    ui_card_set_trail(c, MC_BTN + MC_INSET);
    lv_obj_set_style_margin_bottom(c, 0, 0);   // one card in a chat row: no list gap under it
    // centred on the glass (x 40..426 in the 466 px row): at the row's left edge the round
    // glass cut the cover off and the right side ended short (owner, 16 Dec 9:36 photo)
    lv_obj_align(c, LV_ALIGN_CENTER, 0, 0);
    ui_press_add(c);
    lv_obj_add_event_cb(c, card_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lead = ui_card_lead(c);
    lv_obj_t *ph = box(lead, MC_COVER, MC_COVER, 18, 0x3A3A3C);
    lv_obj_align(ph, LV_ALIGN_LEFT_MID, MC_INSET, 0);
    lv_obj_center(label(ph, &lv_font_montserrat_20, 0x8E8E93, LV_SYMBOL_AUDIO));
    lv_obj_t *img = lv_image_create(lead);
    lv_obj_set_size(img, MC_COVER, MC_COVER);
    lv_obj_set_style_radius(img, 18, 0);   // rounds itself (no clip_corner: see s_art)
    lv_obj_align(img, LV_ALIGN_LEFT_MID, MC_INSET, 0);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(img, LV_OBJ_FLAG_EVENT_BUBBLE);
    cardpic_t *cp = heap_caps_calloc(1, sizeof(*cp), MALLOC_CAP_SPIRAM);
    if (cp) {
        snprintf(cp->id, sizeof(cp->id), "%s", art);
        lv_obj_set_user_data(img, cp);
        lv_obj_add_event_cb(img, card_img_deleted, LV_EVENT_DELETE, cp);
        int slot = 0;
        for (int i = 0; i < 4; i++) if (!s_card_img[i]) { slot = i; break; }
        s_card_img[slot] = img;   // the oldest card just keeps its note glyph
        if (*art) post_job(J_CARD, NULL, art);
    }
    ui_card_set_main(c, title);
    lv_label_set_long_mode(ui_card_main_label(c), LV_LABEL_LONG_SCROLL_CIRCULAR);   // a long song scrolls
    lv_obj_t *sub = ui_card_sub_label(c);
    lv_obj_set_style_text_font(sub, &inter_regular_21, 0);   // the artist, a step under the song
    lv_obj_set_style_text_color(sub, lv_color_hex(0xFFFFFF), 0);   // white, not grey (owner, 16 Dec 5:47 PM)
    lv_obj_set_height(sub, lv_font_get_line_height(&inter_regular_21));
    ui_card_set_sub(c, artist);
    lv_obj_t *col = lv_obj_get_parent(ui_card_main_label(c));
    lv_obj_t *line = lv_obj_create(col);   // the service dot and "Spotify · Bedroom + 5"
    lv_obj_remove_style_all(line);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(line, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(line, LV_PCT(100), lv_font_get_line_height(&inter_semibold_17));
    lv_obj_set_style_margin_top(line, 2, 0);
    lv_obj_t *dot = box(line, MC_DOT, MC_DOT, LV_RADIUS_CIRCLE, mc_dot_col(svc));
    lv_obj_align(dot, LV_ALIGN_LEFT_MID, 0, 0);
    char where[96];
    snprintf(where, sizeof(where), "%s%s%s", svc, *svc ? " \xC2\xB7 " : "", rooms);
    lv_obj_t *wl = one_line(label(line, &inter_semibold_17, 0xFFFFFF, where), 1);   // white (16 Dec 5:47 PM)
    lv_obj_set_width(wl, LV_PCT(100));
    lv_obj_set_style_pad_left(wl, MC_DOT + 6, 0);
    lv_obj_align(wl, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *bar = box(col, LV_PCT(100), MC_BAR, MC_BAR / 2, 0xFFFFFF);   // white on 18% white
    lv_obj_set_style_bg_opa(bar, 46, 0);
    lv_obj_set_style_margin_top(bar, 10, 0);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_t *fill = box(bar, 0, MC_BAR, MC_BAR / 2, 0xFFFFFF);
    lv_obj_t *b = box(c, MC_BTN, MC_BTN, LV_RADIUS_CIRCLE, 0xFFFFFF);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, -MC_INSET, 0);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *bl = label(b, &lv_font_montserrat_20, 0x000000, LV_SYMBOL_PLAY);
    if (playing) lv_label_set_text(bl, LV_SYMBOL_PAUSE);
    lv_obj_center(bl);
    ui_press_add_halo(b);   // the squish and the halo, like every round button
    char *r = heap_caps_malloc(strlen(room) + 1, MALLOC_CAP_SPIRAM);
    if (r) strcpy(r, room);
    lv_obj_add_event_cb(b, mc_btn_cb, LV_EVENT_CLICKED, r);
    lv_obj_add_event_cb(b, mc_btn_deleted, LV_EVENT_DELETE, r);
    // the newest card is the live one
    memset(&s_mc, 0, sizeof(s_mc));
    s_mc.card = c; s_mc.img = img; s_mc.btn_l = bl; s_mc.bar = bar; s_mc.fill = fill;
    snprintf(s_mc.room, sizeof(s_mc.room), "%s", room);
    s_mc.playing = playing;
    s_mc.pos = cJSON_IsNumber(JS(j, "pos")) ? JS(j, "pos")->valueint : 0;
    s_mc.dur = cJSON_IsNumber(JS(j, "dur")) ? JS(j, "dur")->valueint : 0;
    s_mc.at = now_ms();
    lv_obj_add_event_cb(c, mc_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_update_layout(c);
    mc_bar();
#undef JSTR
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
    s_voice_done = xSemaphoreCreateBinary();
    s_voice_one = xSemaphoreCreateMutex();
    if (!s_d || !s_mu || !s_q) { ESP_LOGE(TAG, "no memory: Music is off"); s_d = NULL; return; }
    s_cfix = psram_top_alloc(ART_N * ART_N * 2);   // the playing cover's block, for good (NULL: covers load as before)
    snprintf(s_d->now.state, sizeof(s_d->now.state), "stopped");
    snprintf(s_d->now.repeat, sizeof(s_d->now.repeat), "off");
    nvs_handle_t h;   // the rooms' volume limits as the Mac last gave them (none yet: every room at SONOS_VOL_MAX)
    size_t len = sizeof(s_caps_line);
    if (nvs_open("puffs", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_str(h, CAPS_NVS_KEY, s_caps_line, &len) != ESP_OK || !sp_caps_set(s_caps_line)) s_caps_line[0] = 0;
        nvs_close(h);
    }
    xTaskCreatePinnedToCoreWithCaps(worker, "music", 8192, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM);
#endif
}
