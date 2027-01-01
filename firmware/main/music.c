// music.c: the Music app (Sonos, through the Mac bridge). See music.h.
// Approved mockups: firmware/mockups/sonos-music-v2.png (11 Dec), the four-page
// layout in sonos-music-v4.png (11 Dec).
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
#include "now_pic.h"
#include "voicechat_logic.h"   // vc_downscale565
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
#include "music_log.h"
#include "mem_note.h"
#include "ui_gone.h"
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
#include "status_bubble.h"
#include "now.h"
#include "speaker_tiles.h"
#include "again.h"
#include "sync.h"
#include "talk.h"
#include "app.h"
#include "pwrsleep.h"
#include "live.h"
#include "esp_random.h"
#include "music_ask_card.h"
#include "sonos_direct.h"
#include "first_room.h"
#include "first_logic.h"
#include "sonos_test.h"
#include "owner_guard.h"
#include "sonos_rooms_logic.h"
#include "recents_logic.h"
#include "mac_status.h"
#include "wallclock.h"
#include "esp_crt_bundle.h"
#include "sonos_find.h"
#include "sonos_find_logic.h"
#include "wishes_logic.h"
#include "camplay.h"
#include "sonos_parse.h"
#include "storage.h"
#include "ui_backdrop.h"
#include "ui_cache.h"
#include "sdkconfig.h"
#include "haptic.h"
#include "bigbuf.h"
#include "cam_alert.h"
#include "watch.h"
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
#define COL_SUBTEXT 0xECECEC   // artist · album on Now playing (11 Dec)
#define SHADOW_OPA  90         // ~35%: the text's faint shadow
#define TRACK_OPA   95         // ~37% white: a slider's empty part
#define COL_GREEN   0x30D158   // the selected room's check (every yes is green)
#define COL_APPLE   0xFA2D48   // Apple Music's pink
#define COL_SPOTIFY 0x1DB954   // Spotify's green
#define COL_SPOTIFY_DOT 0x1ED760   // the chat card's service dot (16 Dec)
#define PAGE_W      466
#define PAGES       3   // Now playing, Controls, Recent (20 Dec: no Home page, a pull down goes home; 27 Dec: Speakers
                         // became the room chip's sheet)
// swipe left: on to the next. Home is to the left of Now playing (16 Dec: a quicker way
// home than swiping up); Music still opens on Now playing.
enum { PG_NOW = 0, PG_CTRL = 1, PG_RECENT = 2 };
#define BACK_PCT   65    // the backdrop colours' brightness
#define ART_N   128            // Now playing (220, 176, 140, and 29 Dec 128: the bubble is over it)
#define ART_SIZE "128"
#define THUMB_N 92             // a Recent card's cover: 8 px in from the card's edge, top and bottom (13 Dec)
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
typedef struct { char name[40], line[64], with[40]; bool playing, selected, tv; } mroom_t;   // tv: it plays the TV, which isn't music
typedef struct { char id[12], title[64], kind[10], service[10], art[16], ago[16], room[32]; bool playing; } mrec_t;
typedef struct {
    bool ok, shuffle;
    char room[40], title[80], artist[64], container[64], art[SP_ART_URL], state[10], repeat[4], error[64], transport[16], scheme[24];   // art: an id, or the speaker's link
    int volume, pos, dur; bool vol_known;   // pos, dur: the song's place and length, s (the Mac's; 0 when unknown)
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
static volatile int64_t s_state_ms;   // when the speakers (or the Mac) last said what plays; 0: not yet
static volatile bool s_open;      // the panel is up: poll now-playing, fetch pictures
static volatile bool s_want_open; // a wake found music playing: open it (music_tick)
static volatile bool s_home_idle; // on home (the pal), screen awake: the worker checks for music now and then
static bool s_as_home;            // Music is up as home (music_is_home)
static music_snooze_t s_snz;        // you left Music yourself: not home till new music (12 Dec)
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
static volatile bool s_vol_held;  // a volume is under a finger: no refresh under it

// pictures fetched by the worker, handed to the UI (music_tick) through these slots
enum { PIC_BRIDGE, PIC_CARD, PIC_KEPT };   // where a cover came from ("music cover: ... source")
typedef struct { char id[16]; uint32_t key; int n; uint16_t *px; bool card; uint8_t src; uint32_t col[3]; } mpic_t;   // col: a song's cover's (cover_cols)
#define INBOX 6
static mpic_t s_inbox[INBOX];

// The last few tracks' art and backdrops, kept when they're replaced or Music closes, so going
// back to them is instant and asks the Mac for nothing (11 Dec: the art was gone and
// fetched again every time). Only while PSRAM has room: below PC_FLOOR they're freed as before.
#define PC_KEEP  1                 // covers kept: 3 each held ~430 KB and cut the largest block 376 -> 232 KB (11 Dec)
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

// The gradient's three colours from a cover: top left, top right, bottom. The worker's, with the picture: reading it through
// under the display lock was time taken from a frame at every new song (31 Dec)
static void cover_cols(const uint16_t *px, int n, uint32_t col[3])
{
    col[0] = music_region_avg(px, n, 0, n / 2, 0, n / 2, BACK_PCT);
    col[1] = music_region_avg(px, n, n / 2, n, 0, n / 2, BACK_PCT);
    col[2] = music_region_avg(px, n, 0, n, n / 2, n, BACK_PCT);
}

static bool inbox_put(const char *id, uint32_t key, int n, uint16_t *px, bool card, uint8_t src)   // to the UI
{
    uint32_t col[3] = { 0 };
    if (n == ART_N && !card) cover_cols(px, n, col);   // before the lock
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int slot = -1;
    // the playing song's: only the newest waits (29 Dec, Music up and the screen dark: each new song's stayed, 39 KB a time)
    if (n == ART_N && !card)
        for (int i = 0; i < INBOX; i++)
            if (s_inbox[i].px && s_inbox[i].n == n && !s_inbox[i].card) { heap_caps_free(s_inbox[i].px); s_inbox[i].px = NULL; }
    for (int i = 0; i < INBOX; i++) if (!s_inbox[i].px) { slot = i; break; }
    if (slot >= 0) {
        s_inbox[slot] = (mpic_t){ .key = key, .n = n, .px = px, .card = card, .src = src };
        memcpy(s_inbox[slot].col, col, sizeof(col));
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
    // 140 px and the link half (16 Dec, Now playing blank). Worker task only: PSRAM, static.
    static char url[1400];
    int w = snprintf(url, sizeof(url), "%s%s", sync_bridge_url(), path);
    if (w >= (int)sizeof(url)) { music_log("a request to the Mac too long: not sent, %d", w); return NULL; }
    esp_http_client_config_t cfg = { .url = url, .method = m, .timeout_ms = timeout, .buffer_size = 2048,
                                     .buffer_size_tx = w > 400 ? 1536 : 0 };   // a long picture link: the request line must fit (0: the usual 512)
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    sync_http_auth(c, m, url, body, seal);
    return c;
}

// The Mac asleep (19 Dec: a Recent tap played straight to Sonos, but slowly): each
// art or list request waited out its whole timeout, and a tap's play job queued behind them. After
// one request that gets no answer at all, the Mac is skipped for MAC_DOWN_MS (a 404 is an answer).
#define MAC_DOWN_MS 30000
static volatile int64_t s_mac_down_until;
static bool mac_down(void) { return now_ms() < s_mac_down_until; }
static int s_last_status;

// GET or POST (no body). Returns bytes read, -1 on failure (at once while the Mac is down).
static int request_to(const char *path, esp_http_client_method_t m, char *out, int cap, int timeout, bool force);
static int request(const char *path, esp_http_client_method_t m, char *out, int cap, int timeout)
{
    return request_to(path, m, out, cap, timeout, false);
}
static int request_once(const char *path, esp_http_client_method_t m, char *out, int cap, int timeout, bool *left)
{
    *left = false;
    sync_seal_t *seal = NULL;
    esp_http_client_handle_t c = client(path, m, timeout, false, &seal);
    if (!c) return -1;
    int got = -1;
    bool answered = false;
    s_last_status = 0;
    *left = esp_http_client_open(c, 0) == ESP_OK;
    if (*left && sync_http_write(c, seal, NULL, 0, true)) {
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
        if (!mac_down()) music_log("the Mac didn't answer: skipped for %d s", MAC_DOWN_MS / 1000);
        s_mac_down_until = now_ms() + MAC_DOWN_MS;
    } else { s_mac_down_until = 0; }
    return got;
}
static bool job_waits(void);
static int request_to(const char *path, esp_http_client_method_t m, char *out, int cap, int timeout, bool force)
{
    if (!force && mac_down()) return -1;
    const int64_t t0 = now_ms();
    bool left;
    int got = request_once(path, m, out, cap, timeout, &left);
    if (got < 0 && again_due(m == HTTP_METHOD_POST, path, t0, left, s_last_status, job_waits)) {   // lost in a Wi-Fi drop: once more, if it may be (again.h)
        const bool was = left;
        got = request_once(path, m, out, cap, timeout, &left);
        again_said(m == HTTP_METHOD_POST, path, t0, was, got >= 0);
    }
    return got;
}

static void copy_str(char *dst, size_t n, const cJSON *j) { snprintf(dst, n, "%s", cJSON_IsString(j) ? j->valuestring : ""); }
#define JS(o, k) cJSON_GetObjectItem((o), (k))

static atomic_int s_song_at;   // when another cover's address came in with what plays (ms; 0: its fade is done with it)
static void parse_now(const cJSON *n)
{
    mnow_t *w = &s_d->now;
    w->ok = cJSON_IsTrue(JS(n, "ok"));
    copy_str(w->room, sizeof(w->room), JS(n, "room"));
    copy_str(w->title, sizeof(w->title), JS(n, "title"));
    copy_str(w->artist, sizeof(w->artist), JS(n, "artist"));
    copy_str(w->container, sizeof(w->container), JS(n, "container"));
    static char was[sizeof(w->art)];   // PSRAM (extram.lf)
    copy_str(w->art, sizeof(w->art), JS(n, "art"));
    if (strcmp(was, w->art)) { snprintf(was, sizeof(was), "%s", w->art); atomic_store(&s_song_at, (int)now_ms()); }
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
    w->vol_known = cJSON_IsNumber(v);
    if (s_vol_held) return;   // the rooms' numbers stay under the finger
    w->nmem = 0;
    const cJSON *m;
    cJSON_ArrayForEach(m, JS(n, "members")) {
        if (w->nmem >= MAX_MEMBERS) break;
        copy_str(w->mem[w->nmem].name, sizeof(w->mem[0].name), JS(m, "name"));
        const cJSON *mv = JS(m, "volume");
        w->mem[w->nmem++].volume = cJSON_IsNumber(mv) ? mv->valueint : -1;   // -1: not known (its slider can't be dragged)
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

// The Mac's named groups ("upstairs"), with the limits: kept on the card, for when the Mac is off. Worker only
#define GROUPS_AFTER_CALL_MS 30000   // the call's memory is back by then
#define GROUPS_PATH STORAGE_ROOT "/puffs/music_groups.txt"
static char s_groups[SR_GROUPS_MAX];
static bool s_groups_read;
static const char *groups_kept(void)
{
    FILE *f = !s_groups_read && storage_ready() ? fopen(GROUPS_PATH, "r") : NULL;
    if (storage_ready()) s_groups_read = true;
    if (!f) return s_groups;
    size_t n = fread(s_groups, 1, sizeof(s_groups) - 1, f);
    fclose(f);
    s_groups[n] = 0;
    if (!sr_groups_ok(s_groups)) s_groups[0] = 0;
    return s_groups;
}
static int groups_n(const char *g)   // one a line
{
    int n = *g != 0;
    for (; *g; g++) n += *g == '\n' && g[1];
    return n;
}
static void groups_take(const cJSON *j)   // no line, or a bad one, keeps what Puffs has; "" is none. j NULL: no answer
{
    static int unsaved;   // times in a row the card didn't take them: tried again, three times in all
    const cJSON *g = j ? JS(j, "groups") : NULL;
    const char *why = !j ? "no answer from the Mac" : !cJSON_IsString(g) ? "no list in the answer" : !storage_ready() ? "no card" : NULL;
    if (!why && (!unsaved || unsaved >= 3) && !strcmp(g->valuestring, groups_kept())) {
        music_log("saved groups: %d on the Mac, %s", groups_n(g->valuestring), unsaved ? "only till a restart: the card didn't take them" : "already on Puffs");
        return;
    }
    if (!why && !sr_groups_ok(g->valuestring)) why = "not a list Puffs can use";
    if (why) { music_log("saved groups: not copied (%s), %d on Puffs", why, groups_n(groups_kept())); return; }
    snprintf(s_groups, sizeof(s_groups), "%s", g->valuestring);
    FILE *f = fopen(GROUPS_PATH ".new", "w");   // whole, or the old one stays
    bool ok = f && fputs(s_groups, f) >= 0;
    if (f) ok = fclose(f) == 0 && ok;
    if (ok) { unlink(GROUPS_PATH); ok = rename(GROUPS_PATH ".new", GROUPS_PATH) == 0; }
    unsaved = ok ? 0 : unsaved + 1;
    if (ok) use_log("music: saved groups: %d copied from the Mac", groups_n(s_groups));
    else music_log("saved groups: not copied (the card didn't take them), %d until the next restart", groups_n(s_groups));
}

// The rooms to ask about first (sonos_rooms_logic.h), with the groups: kept on the card. Never had, or not readable: a group
// or "everywhere" starts nothing and they are asked which rooms (want_rooms), so a missing list never plays in a room that should be asked about
#define ASK_FIRST_PATH STORAGE_ROOT "/puffs/music_ask_first.txt"
static char s_first[SR_NAMES_MAX];
static bool s_first_read, s_first_known;
static const char *ask_first(void)   // "Den|Loft", "" none; NULL: not known. Worker only
{
    FILE *f = !s_first_read && storage_ready() ? fopen(ASK_FIRST_PATH, "r") : NULL;
    if (storage_ready()) s_first_read = true;
    if (f) {
        size_t n = fread(s_first, 1, sizeof(s_first) - 1, f);
        fclose(f);
        s_first[n] = 0;
        s_first_known = n > 0 && s_first[n - 1] == '\n';   // whole: its line's end is there
        s_first[n ? n - 1 : 0] = 0;
    }
    return s_first_known ? s_first : NULL;
}
static void ask_first_take(const cJSON *j)   // no line keeps what Puffs has
{
    const cJSON *g = j ? JS(j, "ask_first") : NULL;
    if (!cJSON_IsString(g) || strlen(g->valuestring) + 2 > sizeof(s_first) || strchr(g->valuestring, '\n')) return;
    const char *had = ask_first();
    if (had && !strcmp(had, g->valuestring)) return;
    snprintf(s_first, sizeof(s_first), "%s", g->valuestring);
    s_first_known = true;
    FILE *f = storage_ready() ? fopen(ASK_FIRST_PATH ".new", "w") : NULL;
    bool ok = f && fprintf(f, "%s\n", s_first) > 0;
    if (f) ok = fclose(f) == 0 && ok;
    unlink(ASK_FIRST_PATH);                  // never the old list after a restart: none asks, an old one may not
    if (ok) ok = rename(ASK_FIRST_PATH ".new", ASK_FIRST_PATH) == 0;
    int n = *s_first != 0;
    for (const char *p = s_first; *p; p++) n += *p == '|';
    use_log("music: ask first: %d room%s copied from the Mac%s", n, n == 1 ? "" : "s", ok ? "" : ", not on the card");   // no names
}

// The room music starts in first (first_room.h): Puffs' own setting, handed to sonos_direct.c here, on the worker. The Mac's old
// "start_on" isn't read. 31 Dec's first builds kept the Mac's on the card: taken over once, where Puffs never had one of its own
#define START_ON_PATH STORAGE_ROOT "/puffs/music_start_on.txt"
static bool first_from_card(void)   // true: done with that file
{
    char l[FR_NAME_MAX + 3] = "";
    if (!storage_ready() || !first_room_saved() || !first_room_get(l, sizeof(l))) return false;   // (flash not readable: it stays till that is known)
    FILE *f = fopen(START_ON_PATH, "r");
    if (!f) return true;
    if (!fgets(l, sizeof(l), f)) l[0] = 0;
    fclose(f);
    char *end = strchr(l, '\n');
    if (end) *end = 0;
    if (first_room_never() && end && fr_name_ok(l)) { first_room_set(l, "from the card", 0); return false; }   // the file goes once it's kept
    unlink(START_ON_PATH);
    return true;
}
static void first_apply(void)       // no start is on its way: that one ends with the room it began with
{
    static unsigned seen;
    char name[FR_NAME_MAX + 1];
    const unsigned c = first_room_change();
    if (c == seen) return;
    seen = c;
    first_room_get(name, sizeof(name));
    sd_start_on(name);
}
static void first_gone(void)        // renamed, or away: no start finds it, so all goes as without it
{
    static bool said;
    const char *z[SP_MAX_ZONES], *first = sd_first_name();
    const int n = *first ? sd_names(z, SP_MAX_ZONES) : 0;
    bool there = !n;
    for (int i = 0; i < n; i++) there |= !strcasecmp(z[i], first);
    if (!there && !said) use_log("music: first room: not among the rooms now, music starts as without it");
    said = !there;
}
#define FIRST_TELL_TRIES 3          // an older bridge doesn't take it: again after the next change, or once the Mac was away
static void first_tell(void)        // the Mac's own ways to start music go by it too. In the body, sealed: no address has the name
{
    static unsigned told, seen;
    static int tries;
    static int64_t next;
    char name[FR_NAME_MAX + 1], out[64];
    const unsigned c = first_room_change();
    if (mac_known_offline()) { told = seen = 0; return; }
    if (c != seen) { seen = c; tries = 0; next = 0; }
    if (first_room_never()) return;     // flash was wiped, or it is new: the Mac keeps what it has. "none" is said only once it was asked for
    if (told == c || tries >= FIRST_TELL_TRIES || now_ms() < next || !mac_online() || !first_room_get(name, sizeof(name))) return;
    cJSON *b = cJSON_CreateObject();
    cJSON_AddStringToObject(b, "room", name);
    char *body = cJSON_PrintUnformatted(b);
    cJSON_Delete(b);
    const bool ok = body && watch_post("/music/first", body, out, sizeof(out), 3000) > 0;
    cJSON_free(body);
    if (ok) told = c;
    else { tries++; next = now_ms() + 30000; }
    if (ok || tries == FIRST_TELL_TRIES) music_log("first room: %s", ok ? "the Mac has it" : "the Mac didn't take it");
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
            r->tv = cJSON_IsTrue(JS(it, "tv"));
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
    s_state_ms = now_ms();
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
        // where it last played: every room ("Office + 4", 11 Dec), else the one room
        copy_str(r->room, sizeof(r->room), JS(it, cJSON_IsString(JS(it, "rooms")) && *JS(it, "rooms")->valuestring ? "rooms" : "room"));
        r->playing = cJSON_IsTrue(JS(it, "playing"));
    }
    bool pl[MAX_REC];
    for (int i = 0; i < s_d->nrec; i++) pl[i] = s_d->rec[i].playing;
    int k = music_playing_index(pl, s_d->nrec);   // the one playing now first (11 Dec)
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
typedef enum { J_STATE, J_RECENTS, J_ACT, J_PLAY, J_ROOM, J_WAKE, J_CARD, J_SVOL, J_VOICE, J_LIMITS, J_AGAIN, J_NCOV, J_WISH } jkind_t;
typedef struct { jkind_t k; char a[16]; char v[44]; unsigned asked; } job_t;   // asked: s_asked as it went in
static QueueHandle_t s_q;
static bool job_waits(void) { return s_q && uxQueueMessagesWaiting(s_q); }   // a turn of the volume, say: past HEARD_MS it isn't held up, short looks go on listening

static atomic_uint s_asked;    // presses and asks that change something: a second order never goes out over one (voice_any)
static atomic_llong s_press_ms;   // a press of Play has gone in and has no answer yet: since when, 0: none
static int64_t s_played_ms;    // when the chosen group was last seen playing, 0: not since the start (the worker's)
static bool post_job(jkind_t k, const char *a, const char *v)
{
    if (k == J_PLAY || k == J_AGAIN || ((k == J_ROOM || k == J_ACT) && (!strcmp(a, "play") || !strcmp(a, "pause") || !strcmp(a, "join") || !strcmp(a, "leave") || !strcmp(a, "next") || !strcmp(a, "prev"))))   // pause, other music, a
        atomic_fetch_add(&s_asked, 1);                                                                                  // regrouping; not a look or the volume
    job_t j = { .k = k, .asked = atomic_load(&s_asked) };
    snprintf(j.a, sizeof(j.a), "%s", a ? a : "");
    snprintf(j.v, sizeof(j.v), "%s", v ? v : "");
    // a tap's play goes ahead of the background jobs (19 Dec: too slow to tell it worked)
    BaseType_t ok = !s_q ? pdTRUE : k == J_PLAY || k == J_AGAIN ? xQueueSendToFront(s_q, &j, 0) : xQueueSend(s_q, &j, 0);
    if (ok != pdTRUE) music_log("busy: job %d dropped", k);
    return ok == pdTRUE;
}
// A tap on the Speakers sheet shows at once; till its job is done what the speakers say is older than the tap
static atomic_int s_room_jobs;
static atomic_bool s_room_failed;   // it came to nothing: the tile goes back
static bool post_room(const char *room, bool in)
{
    atomic_fetch_add(&s_room_jobs, 1);
    bool ok = post_job(J_ROOM, in ? "join" : "leave", room);
    if (!ok) { atomic_fetch_sub(&s_room_jobs, 1); atomic_store(&s_room_failed, true); }
    return ok;
}
// the group volume to the speakers: at most one command queued or on its way (a held ring sends no faster than the
// speakers answer); the worker counts each one done, sent or not
static volatile uint32_t s_vol_sent, s_vol_done;
static bool vol_in_flight(void) { return s_vol_sent != s_vol_done; }
static int s_vol_final = -1;   // a held ring's last volume, sent on release (LVGL task)
static int s_vol_from;         // ...and the volume that gesture began at
static unsigned s_vol_drag, s_vol_final_drag;   // each drag or button press its number: the rooms' balance is the one it began with (sonos_direct.c)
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
// What Music's pictures leave free (27 Dec: the Recent covers, 17 KB each, the kept JPEGs and the art took PSRAM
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
    // only with room to spare (27 Dec: Music open with Sonos playing took PSRAM 307 -> 30 KB in 4 s, then the face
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

// Covers without the Mac (22 Dec). Each one that comes is kept on the SD card too, so after a restart, or
// with the Mac off, it's read from there and asked of nobody. A new song's with the Mac off comes from the speaker's own
// picture link. COVERS files, by the picture's key: a new one takes an old one's place, nothing to tidy.
#define COVERS      128
#define COVER_DIR   STORAGE_ROOT "/puffs/covers"
#define COVER_MAX   (256 * 1024)
#define COVER_ALL_MS 8000             // ...and the whole of it takes no longer
#define COVER_QUIET_MS 4000           // nothing came for this long: given up
#define COVER_JOIN_MS 1500            // the plain connection, before any of the secure one's memory (IDF looks once, not again)
#define COVER_LOOK_MS 100             // then: how long one read may stand
#define COVER_BITE 2048               // ...and how much it may ask for: one buffer of the client, so one wait
#define COVER_TLS_FLOOR (40 * 1024)   // internal RAM free before a secure connection for a picture: it can wait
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
// A picture from its service gives way at once: a talk needs its ~40 KB of internal RAM, Music closed, or it only trickles in
static volatile bool s_now_cover;   // it is Now's, asked for by name: it may come in though Music is closed
static bool cover_let_go(int64_t t0) { return live_busy() || (!s_open && !s_now_cover) || now_ms() - t0 > COVER_ALL_MS; }
static uint8_t *cover_get(const esp_http_client_config_t *cfg, int *len)   // one picture, whole; NULL: none, or too big
{
    esp_http_client_handle_t c = esp_http_client_init(cfg);
    if (!c) return NULL;
    bool ours = cfg->is_async;      // from its service: nothing here waits long (29 Dec: a talk waited up to 4 s for the memory)
    uint8_t *b = NULL;
    int n = 0, k = 0;
    int64_t t0 = now_ms(), fed = t0, r;
    esp_err_t e;
    // step by step: the connection first (little memory), then its handshake, never standing in it
    while ((e = esp_http_client_open(c, 0)) == ESP_ERR_HTTP_EAGAIN && ours && !cover_let_go(t0) && now_ms() - t0 < COVER_QUIET_MS) vTaskDelay(pdMS_TO_TICKS(10));
    if (e == ESP_OK && ours) esp_http_client_set_timeout_ms(c, COVER_LOOK_MS);
    fed = now_ms();
    do r = e == ESP_OK ? esp_http_client_fetch_headers(c) : -1;
    while (r == -ESP_ERR_HTTP_EAGAIN && ours && !cover_let_go(t0) && now_ms() - fed < COVER_QUIET_MS);
    if (r >= 0 && esp_http_client_get_status_code(c) == 200) {
        int cap = 0;
        for (;;) {
            if (n == cap) {
                uint8_t *g = cap < COVER_MAX ? heap_caps_realloc(b, cap + 64 * 1024, MALLOC_CAP_SPIRAM) : NULL;
                if (!g) { n = 0; break; }
                b = g;
                cap += 64 * 1024;
            }
            int want = ours && cap - n > COVER_BITE ? COVER_BITE : cap - n;
            k = esp_http_client_read(c, (char *)b + n, want);
            if (ours && cover_let_go(t0)) { n = 0; break; }
            if (k == -ESP_ERR_HTTP_EAGAIN && ours && now_ms() - fed < COVER_QUIET_MS) continue;
            if (k <= 0) break;
            n += k;
            fed = now_ms();
        }
        if (k < 0 || !esp_http_client_is_complete_data_received(c)) n = 0;
    }
    esp_http_client_cleanup(c);
    if (ours && live_busy()) use_log("music: a cover stopped for a talk, internal free %u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    if (n <= 4) { heap_caps_free(b); return NULL; }
    *len = n;
    return b;
}
// The speaker's own picture (http://<speaker>:1400/getaa...), whole, as it comes
static uint8_t *cover_from_speaker(const char *url, int *len)
{
    char ip[16] = "";
    if (sscanf(url, "http://%15[0-9.]:1400/", ip) != 1 || !sp_is_ip(ip) || strncmp(url + 7 + strlen(ip), ":1400/", 6) || !sd_heap_ok()) return NULL;
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = 4000, .buffer_size = 2048, .buffer_size_tx = 1024, .disable_auto_redirect = true };
    return cover_get(&cfg, len);
}
// One that isn't on a speaker (29 Dec): straight from the music service's own picture server, one of the few names in
// recents_logic.c and no other. https, its certificate checked, no redirects, nothing sent but the picture's address
static uint8_t *cover_from_service(const char *url, int *len)
{
    static char at[SP_ART_URL + 32];                     // worker task only; PSRAM (extram.lf)
    if (!rl_outside(url, at, sizeof(at)) || live_busy() || heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < COVER_TLS_FLOOR) return NULL;
    esp_http_client_config_t cfg = { .url = at, .timeout_ms = COVER_JOIN_MS, .is_async = true, .buffer_size = 2048, .buffer_size_tx = 1024,
                                     .crt_bundle_attach = esp_crt_bundle_attach, .disable_auto_redirect = true };
    uint8_t *b = cover_get(&cfg, len);
    static unsigned low = 1 << 20;                       // the least stack ever left: said when it's a new low
    unsigned left = uxTaskGetStackHighWaterMark(NULL);
    if (left < low) use_log("music: a cover from its service, %s, stack left %u B, internal low %u", b ? "ok" : "none", low = left,
                            (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    return b;
}

static char *s_rec_json;
static const char *cover_link(const char *id, char *b, size_t n)   // the picture's own address: the id itself, or the Recent entry's
{
    if (!strncmp(id, "http", 4)) return id;
    return s_rec_json && rl_link(s_rec_json, id, b, n) ? b : "";
}
// one picture, n x n, the caller's to free (NULL: none): kept from before, else from the bridge (a JPEG, or raw
// RGB565 from a bridge not restarted since 20 Dec)
static uint16_t *fetch_px(const char *id, const char *size, int n, uint8_t *from_where)
{
    if (!*id) return NULL;
    int bytes = n * n * 2, len = 0;
    uint32_t key = music_pic_key(id);
    int64_t t0 = now_ms();
    if (n != ART_N && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < (size_t)bytes + MUSIC_PIC_FLOOR) {
        music_log("a cover at %s: PSRAM short", size);
        return NULL;
    }
    uint16_t *px = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
    if (!px) { music_log("a cover at %s: no PSRAM for it, %d B", size, bytes); return NULL; }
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
            else { s_jpg_off = true; music_log("a cover's JPEG wouldn't decode: raw ones from now on"); }
        }
        heap_caps_free(in);
        static char link[SP_ART_URL + 32];   // PSRAM (extram.lf). A Recent of Puffs' own has its link in the list
        const char *from = !ok && got < 0 ? cover_link(id, link, sizeof(link)) : "";
        if (*from && ((in = cover_from_speaker(from, &got)) || (in = cover_from_service(from, &got)))) {   // no Mac: the speaker has it, bigger, or its service
            ok = cover_decode(in, got, px, n);
            if (ok) cover_keep(key, n, in, got);
            heap_caps_free(in);
        }
        if (ok) ESP_LOGI(TAG, "picture %.16s at %s: %d bytes in %d ms, shown after %d more", id, size, got,
                         (int)(t1 - t0), (int)(now_ms() - t1));
        else music_log("a cover at %s: none found, %d B from the Mac", size, got);   // the bridge's "art:" line says why
    }
    *from_where = src;
    if (ok) return px;
    heap_caps_free(px);
    return NULL;
}
static bool fetch_pic(const char *id, const char *size, int n, bool card)   // ...into the inbox for the UI
{
    uint8_t src;
    uint16_t *px = fetch_px(id, size, n, &src);
    if (px && inbox_put(id, music_pic_key(id), n, px, card, src)) return true;
    if (px) music_log("a cover at %s: the inbox is full", size);
    heap_caps_free(px);
    return false;
}

// ---- the Now screen's part (29 Dec): what plays, play again, and one small cover for its card. Asked ahead of its
// pull (now.c now_ready) and as it opens; nothing here polls. s_mu guards s_nc
static struct { char want[SP_ART_URL]; int side; uint32_t key, tried; uint16_t *px; int px_side; uint32_t col; } s_nc;   // PSRAM (extram.lf)
static void now_cover_job(void)       // the worker
{
    static char id[SP_ART_URL];       // PSRAM (extram.lf)
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(id, sizeof(id), "%s", s_nc.want);
    int side = s_nc.side;
    s_nc.want[0] = 0;
    xSemaphoreGive(s_mu);
    if (!*id || talk_busy()) return;
    uint8_t src;
    bool song = side == NOW_COVER_W;   // the playing song's is kept at ART_N, a Recent's at 92
    int n = song ? ART_N : THUMB_N;
    int64_t t0 = now_ms();
    s_now_cover = true;
    uint16_t *px = fetch_px(id, song ? ART_SIZE : "92", n, &src), *out = px ? heap_caps_malloc(side * side * 2, MALLOC_CAP_SPIRAM) : NULL;
    s_now_cover = false;
    uint32_t col = 0;
    if (out) {
        vc_downscale565(px, n, n, n, out, side, side);
        col = music_region_avg(px, n, 0, n, 0, n, BACK_PCT);
    }
    heap_caps_free(px);
    use_log("now cover: %s in %d ms, from %s", out ? "in" : "none", (int)(now_ms() - t0), src == PIC_KEPT ? "memory" : src == PIC_CARD ? "the card" : "the network");
    if (!out) return;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    heap_caps_free(s_nc.px);
    s_nc.px = out;
    s_nc.px_side = side;
    s_nc.key = music_pic_key(id);
    s_nc.col = col;
    xSemaphoreGive(s_mu);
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
// The playing song's cover for Music's next open (27 Dec ladder): ART_N x ART_N (~38 KB) taken once at boot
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
// a Recent tap (19 Dec): the worker's answer, 1 playing / -1 couldn't; and a few
// seconds of quick polls after it so the new song's name and cover come in at once
static volatile int s_play_res;             // 0 not yet, 1 it plays, -1 it didn't start (s_play_why), 2 something else was asked for since
static volatile bool s_play_again;          // its second try is on
static char s_play_why[48];                 // s_mu: why it didn't, for the glass
static struct { bool on; char title[96]; char art[320]; int64_t t0; unsigned ask; lv_obj_t *ring; } s_pend;   // a tapped Recent, till it plays
#define PEND_MAX_MS 150000   // never stuck on "Starting…"
static volatile int64_t s_fast_until;
#define FAST_POLL_MS    4000
#define FAST_POLL_EVERY 400

// ---- the Recent list: from the Mac (it logs what plays all day), kept on the card so it
// still shows, and still plays (straight on the speakers), with the Mac off
#define REC_CACHE STORAGE_ROOT "/puffs/music_recents.json"
// PSRAM is short (11 Dec: 2 KB free with Music open): 32 KB for the bridge's answers, and
// the Recent list's copy exactly as big as the list
#define MBUF (32 * 1024)
static char *s_rec_json;    // PSRAM: the last list, for its play info
static EXT_RAM_BSS_ATTR size_t s_rec_cap;    // its block's size
#define REC_MINE STORAGE_ROOT "/puffs/music_recents_here.json"   // what Puffs noted itself, the Mac off (recents_logic.h)
#define REC_MINE_MAX (16 * 1024)
#define LEARN_AGAIN_MS (5 * 60 * 1000)
static char *brief(size_t n)      // a PSRAM block for a moment, only with room to spare (a failed ask costs the last-resort block)
{
    return heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= n + MUSIC_PIC_FLOOR ? heap_caps_malloc(n, MALLOC_CAP_SPIRAM) : NULL;
}
static size_t card_read(const char *path, char *b, size_t cap)
{
    FILE *f = storage_ready() ? fopen(path, "r") : NULL;
    size_t n = f ? fread(b, 1, cap - 1, f) : 0;
    if (f) fclose(f);
    b[n] = 0;
    return n;
}
static bool recents_merge(char *buf, bool live)   // Puffs' own entries into the Mac's list in buf (MBUF; "": none). false: buf as it was
{
    struct stat st;
    if (!storage_ready() || stat(REC_MINE, &st) != 0 || st.st_size <= 0) return false;
    char *b = brief(REC_MINE_MAX + MBUF);
    if (!b) return false;
    bool ok = card_read(REC_MINE, b, REC_MINE_MAX) &&
              rl_merge(buf, b, wallclock_valid() ? (int64_t)time(NULL) : 0, live, MAX_REC, b + REC_MINE_MAX, MBUF) > 0;
    if (ok) strcpy(buf, b + REC_MINE_MAX);
    heap_caps_free(b);
    return ok;
}
static void recents_keep(char *buf, bool save)   // save: it's the Mac's, from now
{
    if (save && storage_ready()) {
        FILE *f = fopen(REC_CACHE, "w");
        if (f) { fputs(buf, f); fclose(f); }
    }
    if (save) recents_merge(buf, true);
    // One block, from PSRAM's top, and the same one for every list after (31 Dec: a new copy each time Music opened, ~17 KB, landed
    // right above its bands and its slide's picture, and stayed there: the largest free piece went from 1344 to 736 KB)
    const size_t n = strlen(buf) + 1;
    if (n > s_rec_cap) {
        const size_t cap = (n + 4095) & ~(size_t)4095;
        char *at = psram_top_alloc(cap);
        if (!at) return;   // the list before stays
        heap_caps_free(s_rec_json);
        s_rec_json = at;
        s_rec_cap = cap;
    }
    memcpy(s_rec_json, buf, n);
    s_rec_json[s_rec_cap - 1] = 0;
}
static bool recents_from_card(char *buf)
{
    bool had = card_read(REC_CACHE, buf, MBUF) > 0;
    return recents_merge(buf, false) || had;
}
static bool recents_learn(void)   // the Mac off: what plays now, noted as the Mac would. true: a new entry on the card
{
    static uint32_t last;            // the one noted last, and where
    const char *why = sonos_test_on() ? "the silent test" : mac_online() ? "the Mac notes its own" : !storage_ready() ? "no card" : !wallclock_valid() ? "no time yet" : NULL;
    if (why) { music_log("Recent: not noted on Puffs (%s)", why); return false; }
    static uint32_t asked;           // the list that played when a speaker was asked last, and when: not again for the same
    static int64_t asked_at;
    char what[160];
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(what, sizeof(what), "%s|%s", s_d->now.container, *s_d->now.container ? s_d->now.room : s_d->now.title);
    xSemaphoreGive(s_mu);
    if (music_pic_key(what) == asked && now_ms() - asked_at < LEARN_AGAIN_MS) return false;
    asked = music_pic_key(what);
    asked_at = now_ms();
    enum { U = 600, M = 3072, E = 6 * 1024 };
    char *b = brief(U + M + E + SR_NAMES_MAX + 2 * REC_MINE_MAX);
    if (!b) { music_log("Recent: not noted on Puffs (no memory)"); return false; }
    char *uri = b, *meta = uri + U, *entry = meta + M, *names = entry + E, *had = names + SR_NAMES_MAX, *now = had + REC_MINE_MAX, lead[40], ip[16];
    bool ok = false;
    if (!sd_enqueued(uri, U, meta, M)) why = sd_enqueued_why();
    else if (!sd_group_names(names, SR_NAMES_MAX, lead, sizeof(lead), ip, sizeof(ip))) why = "no room known";
    else {
        uint32_t key = music_pic_key(uri) ^ music_pic_key(names) * 31;
        rl_new_t r = { uri, meta, lead, names, ip, (int64_t)time(NULL) };
        if (key == last) why = "the same as last time";
        else if (!rl_entry(entry, E, &r)) why = "nothing Recent can play again";
        else {
            card_read(REC_MINE, had, REC_MINE_MAX);
            FILE *f = rl_add(had, entry, now, REC_MINE_MAX) ? fopen(REC_MINE ".new", "w") : NULL;   // whole, or the old one stays
            if (f) {
                ok = fputs(now, f) >= 0;
                ok = fclose(f) == 0 && ok;
                if (ok) { unlink(REC_MINE); ok = rename(REC_MINE ".new", REC_MINE) == 0; }
            }
            if (ok) last = key;
            else why = "the card didn't take it";
        }
    }
    if (ok) use_log("music: Recent: noted on Puffs");
    else music_log("Recent: not noted on Puffs (%s)", why);
    heap_caps_free(b);
    return ok;
}
// the list for the glass: its play info left out first, so building it takes no internal RAM
// for ~16 metadata strings (cJSON keeps strings under 1 KB in internal RAM)
static void recents_show(char *buf)
{
    sp_json_drop(buf, "meta");
    sp_json_drop(buf, "uri");
    sp_json_drop(buf, "link");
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
// A Recent entry's old rooms, without the ones to ask about first (their list not known: only the one room, as it is grouped)
static bool recent_uri_rooms(const char *id)
{
    if (!recent_uri(id)) return false;
    const char *first = ask_first();
    char here[48];
    if (first) sr_without(s_play_group, first);
    else s_play_group[0] = 0;
    char room[sizeof(s_play_room)];
    snprintf(room, sizeof(room), "%s", s_play_room);
    if (first) sr_without(room, first);
    here_room(here, sizeof(here));
    if (first && *room) return true;
    if (!*here) return false;                // no other room is known: nothing starts
    snprintf(s_play_room, sizeof(s_play_room), "%.39s", here);   // it last played in one of those: where Music is now
    return true;
}
// ...and the group that room is in now, quiet: those leave it first. While it plays, or it is the group on screen, it stays as it is
static bool recent_quiet(void)
{
    static char in[SR_NAMES_MAX], rest[SR_NAMES_MAX], asks[SR_NAMES_MAX];   // PSRAM (extram.lf)
    char here[48];
    bool plays;
    here_room(here, sizeof(here));
    if (*here && !strcasecmp(here, s_play_room)) return true;
    const char *first = ask_first();
    int m = sd_group_of(s_play_room, in, sizeof(in), &plays);
    if (!m) return false;
    if (plays) return true;
    snprintf(rest, sizeof(rest), "%s", in);
    snprintf(asks, sizeof(asks), "%s", in);
    if (first) sr_without(rest, first); else rest[0] = 0;
    if (!strcmp(rest, in)) return true;
    if (*rest) sr_without(asks, rest);
    bool ok = *rest && sd_leave_out(asks, rest);
    use_log("music: ask first: Recent, %s", ok ? "left out" : "nothing started");
    return ok;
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
        xSemaphoreTake(s_mu, portMAX_DELAY);   // the service's sign-in, most likely (11 Dec)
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
    int n = sd_summary(buf, MBUF, s_open && speaker_tiles_up());
    if (!measured && n > 0) {   // what one round with the speakers costs in internal RAM
        measured = true;
        ESP_LOGI(TAG, "direct: internal RAM %u free before, %u after (min ever %u)", (unsigned)before,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    }
    if (n <= 0 || !parse_summary(buf)) return false;
    if (!strcmp(s_d->now.state, "playing")) s_played_ms = now_ms();
    return true;
}

// ---- asked by voice in a call with the Mac off (22 Dec; live_tools.c)
#define VOICE_WAIT_MS 25000        // the speakers' own time-outs add up to less
#define VOICE_STEP    6            // louder, quieter: as the Mac's (puffs_sonos.py)
static struct { char action[12], room[FIND_ROOM_MAX], query[80], text[600], group[SF_GROUP_MAX]; int value; unsigned seq; bool test; } s_voice;   // s_mu. test: the silent test's own
// The silent test's switches (sonos_test.h) count for its own request only: its task, and what the worker does for that. Anybody else's
// goes as ever, also while the test is still winding down
static TaskHandle_t s_test_task, s_worker_task;
static atomic_bool s_test_job;               // what the worker does right now is the test's
static mnow_t *s_keep;                       // s_mu. what Now showed as the silent test began: it stays till that is over (what plays elsewhere goes on, and the test's room is nobody's choice)
__attribute__((unused)) static bool s_keep_plays;
static unsigned s_test_asked, s_test_drops;  // s_asked as its request began, and how often it has dropped that itself since
#ifndef ON_WORKER
#define ON_WORKER (xTaskGetCurrentTaskHandle() == s_worker_task)
#endif
static bool for_test(void) { return sonos_test_asks() && (ON_WORKER ? atomic_load(&s_test_job) : s_test_task && xTaskGetCurrentTaskHandle() == s_test_task); }
static SemaphoreHandle_t s_voice_done, s_voice_one;   // one asks at a time: a call, or the music that waited for its end

static void voice_now(char *out, size_t n)   // what's playing, from the last answer
{
    const mnow_t *w = &s_d->now;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool on = !strcmp(w->state, "playing");
    char more[40] = "";
    if (w->nmem > 1) snprintf(more, sizeof(more), " and %d more room%s", w->nmem - 1, w->nmem > 2 ? "s" : "");
    if (!*w->title && !on) snprintf(out, n, "Nothing is playing in %s. Volume %d of %d.", w->room, w->volume, VOL_CAP);
    else snprintf(out, n, "%s in %s%s: %s%s%s%s%s%s. Volume %d of %d.", on ? "Playing" : "Paused", w->room, more, *w->title ? w->title : "something",
                  *w->artist ? " by " : "", w->artist, *w->container ? " (" : "", w->container, *w->container ? ")" : "", w->volume, VOL_CAP);
    xSemaphoreGive(s_mu);
}
// ---- several rooms by voice (sonos_rooms_logic.h): what was said becomes room names here, and one group only as
// something is about to start on them
static char s_want[SR_NAMES_MAX], s_rooms_note[200];   // "Den|Loft" ("": the room as it is grouped); what to say about them. Worker only
// ---- rooms asked about first (29 Dec: a group asks before it includes one). A group, "everywhere", or the Mac's group that
// left one out: the music starts on the others, and "Include the Den too?" is asked. Only a yes brings it in, once the
// music plays; a no, or no answer, leaves it out. One request's at a time; a try again keeps it
#define OFFER_MS (10 * 60 * 1000)
enum { OFFER_NONE, OFFER_OPEN, OFFER_YES, OFFER_NO };
static atomic_int s_offer;
static char s_offer_rooms[256], s_offer_with[40];   // s_mu: "Den|Loft", and a room of the music they'd join
static char s_first_out[256];                       // worker only: rooms to ask about first that they said no to themselves
static char s_offer_mac[256], s_offer_said[520];    // s_mu: left out by the Mac for the next request; their words with it
static int64_t s_offer_at;                          // s_mu
static bool s_offer_again;                          // s_mu: the question was asked once more
static void offer_rooms(char *out, size_t n) { xSemaphoreTake(s_mu, portMAX_DELAY); snprintf(out, n, "%s", s_offer_rooms); xSemaphoreGive(s_mu); }
static void offer_over(void)                        // no answer came: it stays out
{
    int was = OFFER_OPEN;
    if (atomic_compare_exchange_strong(&s_offer, &was, OFFER_NO)) use_log("music: ask first: no answer, left out");
}
static char s_only_asked[40], s_only_yes[40];       // s_mu: "that is only the Den" was asked; and was answered with a yes
static int64_t s_only_at;
#define ONLY_MS (2 * 60 * 1000)
static void offer_new(const char *said)             // another request: nothing of the last one's holds
{
    offer_over();
    bool yes = said && sr_yes(said);
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(s_offer_rooms, sizeof(s_offer_rooms), "%s", s_offer_mac);
    snprintf(s_offer_said, sizeof(s_offer_said), "%s", said ? said : "");
    s_offer_mac[0] = s_offer_with[0] = 0;
    s_offer_again = false;
    snprintf(s_only_yes, sizeof(s_only_yes), "%s", yes && now_ms() - s_only_at < ONLY_MS ? s_only_asked : "");
    s_only_asked[0] = 0;
    s_offer_at = now_ms();
    atomic_store(&s_offer, *s_offer_rooms ? OFFER_OPEN : OFFER_NONE);
    xSemaphoreGive(s_mu);
}
static void offer_ask(char *out, size_t n)          // the question, for GPT to say; in a call only
{
    char list[256], rooms[200], more[560];
    if (atomic_load(&s_offer) != OFFER_OPEN || !live_busy()) return;
    offer_rooms(list, sizeof(list));
    sr_the_rooms(list, rooms, sizeof(rooms));
    snprintf(more, sizeof(more), " It leaves out %.150s for now. Then ask exactly: Include %.150s too? If they say yes, call music with action "
             "include; if no, action leave_out. No answer leaves it out.", rooms, rooms);
    strlcat(out, more, n);
    use_log("music: ask first: asked");
}
static bool first_out(const sr_pick_t *p, const char *const *names, int c, uint32_t *out, char *say, size_t n)   // which of p's rooms stay out; false: not known
{
    const char *list = ask_first();
    int gone = 0, k = 0;
    static char said[sizeof(s_offer_said)];      // PSRAM (extram.lf)
    char kept[sizeof(s_offer_rooms)];
    for (int i = 0; i < c; i++) k += p->want >> i & 1;
    uint32_t loose = p->want & ~p->named;
    uint32_t first = list ? sr_ask_first(list, names, c, &gone) : p->want;
    // GPT may spell a group out room by room: then a room counts as named only if it is in their own words
    if (k > 1) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        snprintf(said, sizeof(said), "%s", s_offer_said);
        xSemaphoreGive(s_mu);
        for (int i = 0; i < c; i++) if (first >> i & 1 && !sr_heard(said, names[i])) loose |= p->want & 1u << i;
    }
    offer_rooms(kept, sizeof(kept));             // the same request again: the same rooms
    int g2;
    if (list) loose |= p->want & sr_ask_first(kept, names, c, &g2);
    *out = loose & first;
    if (!loose || (list && !gone)) return true;
    use_log("music: ask first: nothing started, %s", list ? "one of those rooms isn't there now" : "the list isn't on Puffs yet");
    snprintf(say, n, "Not played: %s, so no group is started by itself. Ask in one short question which rooms they mean, by name.",
             list ? "one of the rooms to ask about first can't be seen right now" : "Puffs doesn't have the list of rooms to ask about first yet");
    return false;
}
static void only_ask(const char *name)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(s_only_asked, sizeof(s_only_asked), "%s", name);
    s_only_at = now_ms();
    xSemaphoreGive(s_mu);
}
// p is one room to ask about first, and no other: it starts there only if they named it themselves, or said yes to just that.
// A no to it with a group beside it: that group without it (p). false: nothing may start
static bool only_room(sr_pick_t *p, const char *const *names, int c, char *out, size_t n)
{
    static char said[sizeof(s_offer_said)];      // PSRAM (extram.lf)
    int at = __builtin_ctz(p->want);
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(said, sizeof(said), "%s", s_offer_said);
    bool yes = !strcmp(s_only_yes, names[at]);
    xSemaphoreGive(s_mu);
    int v = yes ? 1 : sr_only(said, names, c, at, groups_kept());
    if (v > 0) { p->named |= p->want; return true; }
    uint32_t g = v < 0 ? sr_group_said(said, names, c, groups_kept()) & ~p->want : 0;
    if (g) {
        use_log("music: ask first: a no to the one room passed on, the group without it");
        p->want = g;
        p->named = 0;
        p->one = !(g & (g - 1));
        return true;
    }
    use_log("music: ask first: nothing started, %s", v < 0 ? "they said no to that room" : "that room wasn't clearly named");
    if (v < 0) snprintf(out, n, "Not played: they said no to the %s. Ask in one short question which rooms they mean.", names[at]);
    else {
        only_ask(names[at]);
        snprintf(out, n, "Not played: that is only the %s, and they didn't clearly name it. Ask in one short question whether they mean it, and then name it in room.", names[at]);
    }
    return false;
}
static bool first_split(sr_pick_t *p, const char *const *names, int c, char *out, size_t n)   // p without those; they're to be asked about. false: nothing may start
{
    uint32_t no = 0, first = 0;
    int gone = 0;
    s_first_out[0] = 0;
    if (ask_first()) first = sr_ask_first(ask_first(), names, c, &gone);
    if (p->want && !(p->want & (p->want - 1)) && (!ask_first() || first & p->want) && !only_room(p, names, c, out, n)) return false;
    uint32_t many = p->want & (p->want - 1);
    if (many && first) {                         // "upstairs, including the Den", "upstairs but not the Den": answered already, whatever GPT passed on
        static char said[sizeof(s_offer_said)];  // PSRAM (extram.lf)
        xSemaphoreTake(s_mu, portMAX_DELAY);
        snprintf(said, sizeof(said), "%s", s_offer_said);
        xSemaphoreGive(s_mu);
        for (int i = 0; i < c; i++) {
            int v = first >> i & 1 ? sr_with(said, names, c, i, groups_kept()) : 0;
            if (!v && first >> i & 1 && sr_only(said, names, c, i, groups_kept()) < 0) v = -1;   // "upstairs, and leave the Den out"
            if (v > 0) { p->want |= 1u << i; p->named |= 1u << i; }
            if (v < 0) { p->want &= ~(1u << i); p->named &= ~(1u << i); }
        }
        if (!p->want) { snprintf(out, n, "Nothing changed: that leaves no room. Ask in one short question which rooms they mean."); return false; }
    }
    if (!first_out(p, names, c, &no, out, n)) return false;
    if (many) for (int i = 0; i < c; i++) if (first >> i & 1 && !(p->want >> i & 1)) {   // out as surely as one that is asked about: quiet, before anything starts
        strlcat(s_first_out, *s_first_out ? "|" : "", sizeof(s_first_out));
        strlcat(s_first_out, names[i], sizeof(s_first_out));
    }
    if (!no) return true;
    char list[sizeof(s_offer_rooms)] = "";
    for (int i = 0; i < c; i++) if (no >> i & 1) { strlcat(list, *list ? "|" : "", sizeof(list)); strlcat(list, names[i], sizeof(list)); }
    p->want &= ~no;
    if (!p->want) {
        static char rooms[160];
        sr_the_rooms(list, rooms, sizeof(rooms));
        use_log("music: ask first: nothing else in that group, asked back");
        if (!strchr(list, '|')) only_ask(list);
        snprintf(out, n, "Not played: that is only %s. Ask in one short question whether they mean it, and then name it in room.", rooms);
        return false;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(s_offer_rooms, sizeof(s_offer_rooms), "%s", list);
    int none = OFFER_NONE;
    if (atomic_compare_exchange_strong(&s_offer, &none, OFFER_OPEN)) s_offer_at = now_ms();
    xSemaphoreGive(s_mu);
    return true;
}
// No room said, or Play on what one room has loaded (said: that room): the group as it is. While it plays, whoever is in it is in
// on purpose; quiet, it starts as "upstairs" does, without the rooms to ask about: less, and s_want holds the others
static bool here_rooms(const char *room_said, bool skip, bool *less, char *out, size_t n)   // skip: next or previous, which may start it too
{
    *less = false;
    static char in[SR_NAMES_MAX];                // PSRAM (extram.lf)
    const char *names[SP_MAX_ZONES];
    bool plays;
    sr_pick_t p = { 0 };
    if (!sd_group_of("", in, sizeof(in), &plays)) { snprintf(out, n, "The speakers didn't answer. Nothing changed."); return false; }
    if (plays) return true;
    if (skip) {                                  // a request of its own then (a play has begun its own already)
        static char said[sizeof(s_offer_said)];  // PSRAM (extram.lf)
        live_you_said(said, sizeof(said));
        offer_new(said);
    }
    int c = sd_names(names, SP_MAX_ZONES), left = 0;
    p.want = sr_ask_first(in, names, c, &left);   // (which of names those are)
    uint32_t all = p.want;
    if (*room_said) p.named = sr_ask_first(room_said, names, c, &left);
    if (!first_split(&p, names, c, out, n)) return false;
    size_t k = 0;
    *less = p.want != all;
    if (*less) s_want[0] = 0;
    if (*less) for (int i = 0; i < c; i++) if (p.want >> i & 1 && k + strlen(names[i]) + 2 < sizeof(s_want)) k += (size_t)snprintf(s_want + k, sizeof(s_want) - k, "%s%s", k ? "|" : "", names[i]);
    return true;
}
static bool s_new_music;                         // worker only: this request starts other music, so its leader may be another room
static char s_apart_now[sizeof(s_offer_rooms) + sizeof(s_first_out)];   // worker only: the rooms to ask about first, for sd_form
static bool s_unsure;                            // ...they couldn't be confirmed out and quiet
static bool leave_first(char *out, size_t n)     // before anything starts: they are out, and quiet. Checked for the Mac's group too
{
    char list[256];
    offer_rooms(list, sizeof(list));
    snprintf(s_apart_now, sizeof(s_apart_now), "%s%s%s", list, *list && *s_first_out ? "|" : "", s_first_out);
    s_unsure = false;
    if (!*s_apart_now) return true;
    int64_t t0 = now_ms();
    if (sd_leave_out(s_apart_now, *s_want ? s_want : NULL)) {
        if (*list) use_log("music: ask first: left out, %d ms", (int)(now_ms() - t0));
        return true;
    }
    // not sure of one: the others play by a leader outside its group, which it can't hear (30 Dec: never drop the request for it)
    bool plays;
    if (s_new_music && !*s_want && sd_group_of("", s_want, sizeof(s_want), &plays)) sr_without(s_want, s_apart_now);
    s_unsure = s_new_music && *s_want;
    use_log("music: ask first: couldn't be taken out%s, %d ms", s_unsure ? ", the others play apart from it" : ", nothing started", (int)(now_ms() - t0));
    if (s_unsure) return true;
    char rooms[120];
    sr_the_rooms(s_apart_now, rooms, sizeof(rooms));
    snprintf(out, n, "Not played: the speakers didn't confirm that %s is out of the group, so nothing was started.", rooms);
    return false;
}
static void bring_first(char *out, size_t n)     // they said yes: in, once that music plays
{
    char list[256], with[40], name[48];
    static const char *const LOG[] = { "it joined", "not added, the music has stopped", "not added, its TV is on", "not added, its volume wasn't confirmed", "it didn't join" };
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(list, sizeof(list), "%s", s_offer_rooms);
    snprintf(with, sizeof(with), "%s", s_offer_with);
    xSemaphoreGive(s_mu);
    snprintf(out, n, "Nothing changed: there is nothing to add it to.");
    if (atomic_load(&s_offer) != OFFER_YES || !*with) return;
    out[0] = 0;
    for (const char *p = list; *p; p += strcspn(p, "|"), p += *p == '|') {
        snprintf(name, sizeof(name), "%.*s", (int)strcspn(p, "|"), p);
        sd_bring_t r = sd_bring(name, with);
        use_log("music: ask first: %s", LOG[r]);
        size_t k = strlen(out);
        snprintf(out + k, n - k, r == SD_BROUGHT ? "%s%s plays along now, at the same volume." : r == SD_BRING_OVER ? "%sThat music has stopped, so nothing changed in %s."
                 : r == SD_BRING_TV ? "%sThe TV is on in %s, so it was left alone." : r == SD_BRING_LEVEL ? "%sNot added: the volume in %s couldn't be checked."
                 : "%s%s didn't join: the speakers didn't confirm it.", k ? " " : "", name);
    }
}

static char s_take[SR_NAMES_MAX];                // worker only, PSRAM (extram.lf): rooms that play even off a TV that is on, for sd_form
static char s_take_said[sizeof(s_offer_said)];   // s_mu: their words with this request, for its later tries too ("play" since then names no room)
static atomic_bool s_take_fresh, s_take_spent;   // another request; its order went out: a TV that is on after that was put on again
static void take_new(void)                       // other music is asked for
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    memcpy(s_take_said, s_offer_said, sizeof(s_take_said));
    xSemaphoreGive(s_mu);
    atomic_store(&s_take_spent, false);
    atomic_store(&s_take_fresh, true);
}
// names[i] was asked for by its name: as the place in their own words too, not only in what GPT passed on. sure: the Mac found that
static void take_add(const char *const *names, int c, int i, bool sure)
{
    if (for_test()) return;                      // it names a room and never takes its TV: one may be switched on right before the order
    static char said[sizeof(s_offer_said)];      // PSRAM (extram.lf)
    xSemaphoreTake(s_mu, portMAX_DELAY);
    memcpy(said, s_take_said, sizeof(said));
    xSemaphoreGive(s_mu);
    if (atomic_load(&s_take_spent) || (!sure && sr_only(said, names, c, i, groups_kept()) <= 0)) return;
    strlcat(s_take, *s_take ? "|" : "", sizeof(s_take));
    strlcat(s_take, names[i], sizeof(s_take));
}
static bool want_rooms(const char *said, bool *one, bool start, char *out, size_t n)   // false: out says what isn't clear
{
    const char *names[SP_MAX_ZONES];
    sr_pick_t p;
    int c = sd_names(names, SP_MAX_ZONES);
    sr_t r = sr_pick(said, names, c, groups_kept(), &p);
    s_want[0] = s_rooms_note[0] = 0;
    size_t k = 0;
    if (r == SR_OK) {
        if (start && !first_split(&p, names, c, out, n)) return false;
        for (int i = 0; i < c; i++) if (p.want >> i & 1 && k + strlen(names[i]) + 2 < sizeof(s_want)) k += (size_t) snprintf(s_want + k, sizeof(s_want) - k, "%s%s", k ? "|" : "", names[i]);
        if (s_new_music) for (int i = 0; i < c; i++) if (p.want & p.named & 1u << i) take_add(names, c, i, false);
        if (p.off) snprintf(s_rooms_note, sizeof(s_rooms_note), " Not on right now: %d of those rooms.", p.off);
        *one = p.one;
        return true;
    }
    use_log("music: rooms: asked back, %s", r == SR_NONE_LEFT ? "none left that is on" : r == SR_UNCLEAR ? "more than one it could be" : "no such room or group");
    static char all[360];                       // PSRAM (extram.lf)
    char kept[120];
    all[0] = 0;
    for (int i = 0; i < c && k + 44 < sizeof(all); i++) k += snprintf(all + k, sizeof(all) - k, "%s%s", k ? ", " : "", names[i]);
    int g = sr_group_names(groups_kept(), kept, sizeof(kept));
    if (r == SR_NONE_LEFT) snprintf(out, n, "Nothing changed: that leaves no room that is on. Ask in one short question which rooms they mean. The rooms are %s.", all);
    else snprintf(out, n, "Nothing changed: %s %s. Ask in one short question which they mean, don't guess. The rooms are %s.%s%s%s",
                  r == SR_UNCLEAR ? "more than one room could be" : "there's no speaker or group called", p.what, all,
                  g ? " Their named groups: " : "", g ? kept : "", g ? "." : "");
    return false;
}
static void offer_place(void) { xSemaphoreTake(s_mu, portMAX_DELAY); snprintf(s_offer_with, sizeof(s_offer_with), "%s", sd_room()); xSemaphoreGive(s_mu); }
static bool s_gather;                        // worker only: the others join once it plays, so the answer waits a moment for them
#define HEAD_START_MS 1500
#define FIND_MS   20000            // the search itself, sign-in and all
static sf_mark_t s_mark_was, s_mark_is;   // the leader before the order, and as last looked at (s_mu)
static bool s_pressed;                    // worker only: this order had its one Play
static int64_t s_sent_ms;                 // worker only: when Puffs' own order went to the leader
static char s_find_was[224], s_find_group[SF_GROUP_MAX];   // what the room played before, and the group asked for (worker only)
static void head_start(void)                 // the others are asked in, all at once, and get a moment: they start together then. Who is slower joins later
{
    char tv[120], late[120];
    if (!*s_want) return;
    if (sd_first_waits()) { sd_join_step(); return; }   // they join once it plays (first_plays)
    if (for_test() && sonos_test_late()) { sd_join_hold(25000); return; }   // (the silent test compares the two)
    for (int64_t by = now_ms() + (for_test() ? sonos_test_head(HEAD_START_MS) : HEAD_START_MS); now_ms() < by;) {
        int ms = sd_join_step();
        if (ms < 0) break;
        vTaskDelay(pdMS_TO_TICKS(ms > 200 ? 200 : ms));
    }
    sd_not_with_lead(tv, late, sizeof(tv));
    if (sd_first_late()) snprintf(s_rooms_note, sizeof(s_rooms_note), " It didn't start in %.40s, so the others play without it for now: say so.", sd_first_name());
    size_t k = strlen(s_rooms_note);
    if (*tv) snprintf(s_rooms_note + k, sizeof(s_rooms_note) - k, " The TV is on in %.60s, so it was left out: say so.", tv);
    k = strlen(s_rooms_note);
    if (*late) snprintf(s_rooms_note + k, sizeof(s_rooms_note) - k, " %.60s hasn't joined yet and is asked again.", late);
}
static bool want_form(char *out, size_t n)   // their leader is ready, the others join as it goes on; false: nothing may start, out says why
{
    char tv[120];
    if (!leave_first(out, n)) return false;
    if (!*s_want && !sd_first_here(s_want, sizeof(s_want), s_new_music)) { offer_place(); return true; }
    int64_t t0 = now_ms();
    int asked = 1;
    for (const char *p = s_want; *p; p++) asked += *p == '|';
    sd_form_t r = sd_form(s_want, s_apart_now, s_take, s_unsure, !s_new_music && !for_test(), tv, sizeof(tv));
    use_log("music: rooms: %d asked for: %s%s, %d ms", asked, r == SD_FORMED ? "one leads them" : r == SD_FORM_TV ? "not grouped, the TV is on"
            : r == SD_FORM_SILENT ? "not grouped, the speakers didn't answer" : "not grouped, no leader was ready",
            r == SD_FORMED && *tv ? ", one or more left out for the TV" : "", (int)(now_ms() - t0));   // no names
    if (r == SD_FORM_TV) snprintf(out, n, "Not played: the TV is on in %s, so the music didn't start. Nothing changed.", tv);
    else if (r == SD_FORM_SILENT) snprintf(out, n, "The speakers didn't answer. Nothing changed.");
    else if (r == SD_FORM_NOT) snprintf(out, n, "Not played: the speakers didn't finish regrouping, so the music wasn't started.");
    if (r != SD_FORMED) return false;
    offer_place();
    s_gather = sd_first_waits();
    head_start();
    return true;
}

static void first_joins(void)                // the first room plays: the others, all at once, and what is to be said about them
{
    if (!s_gather) return;
    for (int64_t by = now_ms() + 15000; sd_first_going() && now_ms() < by;) {   // (its position moves within a second; what was loaded gets as long as an order)
        int ms = sd_join_step();
        if (ms < 0) break;
        vTaskDelay(pdMS_TO_TICKS(ms > 200 ? 200 : ms));
    }
    if (sd_first_waits()) return;
    s_gather = false;
    head_start();
}
static bool first_over(void)                 // the first room refused it, or says nothing: the others are grouped, and have what an order must change read
{
    static sf_mark_t m;                      // PSRAM (extram.lf)
    if (!sd_first_waits()) return false;
    sd_form_t r = sd_first_over(s_apart_now, s_take, s_unsure);
    use_log("music: first room: it didn't start there, %s", r == SD_FORMED ? "the others play" : "and no other room can");
    if (r != SD_FORMED) return false;
    s_gather = true;
    head_start();
    sd_join_hold(FIND_MS + 5000);
    memset(&m, 0, sizeof(m));
    for (int k = 0; k < 3 && !m.ok; k++) { sd_ask_again(); sd_mark(&m, NULL); }
    if (!*m.group) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_mark_was = m;
    memset(&s_mark_is, 0, sizeof(s_mark_is));
    snprintf(s_voice.group, sizeof(s_voice.group), "%s", m.group);
    xSemaphoreGive(s_mu);
    snprintf(s_find_group, sizeof(s_find_group), "%s", m.group);
    s_pressed = false;
    return true;
}
static sd_play_t play_first(const char *where)   // s_play_uri to that room's leader; refused by the first room: to the others, at once
{
    sd_play_t r = sd_play(s_play_uri, s_play_meta, where, NULL);
    if (r > SD_PLAY_REFUSED || !first_over()) return r;
    s_sent_ms = now_ms();
    r = sd_play(s_play_uri, s_play_meta, sd_room(), NULL);
    sd_join_hold(0);
    return r;
}

static bool rooms_act(const char *action, int value, char *out, size_t n)   // pause or volume in several rooms; false: another action
{
    bool up = !strcmp(action, "louder"), down = !strcmp(action, "quieter"), vol = !strcmp(action, "volume"), ok = true;
    if (!strcmp(action, "pause")) {
        snprintf(out, n, sd_pause_rooms(s_want) ? "Paused in those rooms." : "That didn't work: the speakers didn't answer.");
        return true;
    }
    if (!up && !down && !vol) return false;
    int by = up ? VOICE_STEP : -VOICE_STEP;
    char name[40];
    if (vol) for (const char *p = s_want; *p; p += strcspn(p, "|"), p += *p == '|') {   // a number they said: each of them exactly there, up to its own limit
        snprintf(name, sizeof(name), "%.*s", (int)strcspn(p, "|"), p);
        ok &= sd_svol(name, value);
    }
    else ok = strchr(s_want, '|') ? sd_vol_rooms(s_want, by) : sd_svol_by(s_want, by);   // together, in proportion
    snprintf(out, n, ok ? "The volume changed in those rooms, each within its own limit." : "The volume didn't change in every room: a speaker didn't take it.");
    return true;
}
#define PRESS_WAIT_MS 5000
static bool plays_or_press(void)             // the leader took Play: it plays, or gets one more. false: it still stands there
{
    static sf_mark_t m;                      // PSRAM (extram.lf)
    int still = 0;
    bool sent = false;
    for (int64_t end = now_ms() + PRESS_WAIT_MS; now_ms() < end; vTaskDelay(pdMS_TO_TICKS(400))) {
        sd_mark(&m, NULL);
        if (!strcmp(m.state, "PLAYING")) return true;
        bool stands = !strcmp(m.state, "STOPPED") || !strcmp(m.state, "PAUSED_PLAYBACK");
        still = stands ? still + 1 : 0;
        if (still < 3) continue;
        if (sent) return false;
        sent = true;
        still = 0;
        use_log("music: it has it loaded and stands still: Play once more, %s", sd_start(m.lead) ? "taken" : "no answer");
        end = now_ms() + PRESS_WAIT_MS;
    }
    return !still;                           // it is loading, or doesn't say
}
static sd_play_t s_tap_sent;                 // worker only: how its latest order went
static struct { char id[12]; sf_mark_t was; int64_t at; sd_play_t r; } s_out;   // worker only, PSRAM (extram.lf): voice_play's order went out and nobody knows how; the leader before it
static atomic_llong s_out_ms;                // when it did; 0: none, or it plays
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
    if (!want_form(out, n)) return;
    char where[40];
    snprintf(where, sizeof(where), "%s", sd_room());
    static sf_mark_t was;                    // PSRAM (extram.lf)
    sd_mark(&was, NULL);
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_mark_was = was;
    memset(&s_mark_is, 0, sizeof(s_mark_is));
    xSemaphoreGive(s_mu);
    s_pressed = false;
    s_sent_ms = now_ms();
    s_tap_sent = recent_uri(id) ? play_first(where) : SD_PLAY_NOT_SENT;   // the room they said, else the one picked in Music, as a tap does
    bool ok = s_tap_sent == SD_PLAY_PLAYS && plays_or_press(), out_ = !ok && s_tap_sent > SD_PLAY_REFUSED;
    memset(&s_out, 0, sizeof(s_out));
    if (out_) { snprintf(s_out.id, sizeof(s_out.id), "%s", id); s_out.was = was; s_out.at = s_sent_ms; s_out.r = s_tap_sent; }
    atomic_store(&s_out_ms, out_ ? s_sent_ms : 0);
    if (ok) {
        sd_first_plays(NULL);
        s_fast_until = now_ms() + FAST_POLL_MS;
        snprintf(out, n, "Started %s in %s.", title, sd_room());
    } else snprintf(out, n, "%s didn't start: %s.", title, sd_refused() ? "the speakers refused it" : "the speakers didn't answer");
}
#define WATCH_MS     40000
#define WATCH_GAP_MS 2000
static struct { unsigned asked; int64_t at; bool started, left, list; const char *no, *id; unsigned number; } s_try;   // one order's at a time (s_watching). id: a finger's Recent, NULL: asked for by name
static bool by_list(void) { return s_try.id || s_try.list; }   // Puffs told the speaker itself: a Recent tap, or the same wish again
static int64_t s_quiet_at;                // worker only: since when the leader says nothing (0: it speaks)
static int64_t s_plays_ms;                // ...when the new music was seen to play
static int s_quiet_ms;                    // ...and how long that was in all, for this request
static atomic_uint s_wish_asks;           // s_asked of the request that starts what its words led to before
#define WISH_READY_MS 6000
static atomic_llong s_order_ms;           // when the order went out
static atomic_bool s_test_pressed;
static atomic_llong s_test_order_ms, s_other_order_ms;   // the silent test's latest, and anybody else's: each try once
static bool s_had_music;                   // worker only: music played there already as the latest request came, as last heard
static bool s_order_unsure;               // ...and nobody said that it arrived: its leader isn't to blame
static int64_t s_req_ms;                     // when the latest request by voice began
#define KEEP_MS 60000                     // music asked for is tried this long before it is given up
static atomic_bool s_watching;
static atomic_bool s_later_busy;             // music asked for in a call is being started, after it
static bool plays(const char *text) { return !strncmp(text, "Playing ", 8) || !strncmp(text, "Started ", 8); }
static bool try_other(void) { return live_busy() || atomic_load(&s_asked) != s_try.asked; }
// ---- any music by name (sonos_find.h): this worker finds the room, the caller's task asks Sonos, this worker then
// asks the speaker itself. The search never holds the worker up, so the Music app goes on meanwhile
#define HEARD_MS  15000            // a streaming playlist takes the speaker a few seconds, a sleepy amplifier more
#define HEARD_WAIT_MS 50000
#define HEARD_GAP 700
#define HEARD_QUIET_MS 30000      // a speaker that loads new music answers nothing meanwhile, 17 s and more: waited for (30 Dec)
#define HEARD_LOGS 6
#define ANY_MS    32000            // all of it but the listening: past this nothing more is started
static char s_zero_line[48];              // s_mu: the rooms at 0 as the last music started, for its card
static atomic_bool s_silent;              // the last answer's rooms are all at 0 or muted: said, never changed
#define SILENT_NOW   " The volume there is at 0, so nothing is heard until they turn it up: say so."
#define SILENT_LATER " The volume there is at 0, so it won't be heard until they turn it up: say that too."
static void find_now(char *out, size_t n, bool *playing)
{
    const mnow_t *w = &s_d->now;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    *playing = !strcmp(w->state, "playing");
    snprintf(out, n, "%s|%s|%s", w->title, w->artist, w->container);
    xSemaphoreGive(s_mu);
}
static char s_talk_group[SF_GROUP_MAX];     // s_mu: asked for in a talk, the group it would play in as it is now; "": not grouped that way yet
static bool wish_known(void);
static bool recent_same(const char *query, char id[12], char *title, size_t n)   // Recent has just that title
{
    id[0] = 0;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (int i = 0; i < s_d->nrec && !*id && !for_test(); i++) if (sf_same(query, s_d->rec[i].title)) { snprintf(id, 12, "%s", s_d->rec[i].id); snprintf(title, n, "%s", s_d->rec[i].title); }
    xSemaphoreGive(s_mu);
    return *id != 0;
}
static void voice_find(const char *query, char *buf, char *out, size_t n)   // out "": Sonos is to be asked, for group
{
    if (!s_rec_json && recents_from_card(buf)) { recents_keep(buf, false); recents_show(buf); }
    char title[64] = "", id[12], group[SF_GROUP_MAX];
    if (live_busy() && recent_same(query, id, title, sizeof(title))) {   // surely that one: at once, in the talk. (Else wish_find sends it, and it is watched)
        voice_play(title, buf, out, n);
        if (!strncmp(out, "Started ", 8) || !strncmp(out, "Not played: the ", 16)) return;
    }                                        // its answer got lost: looked at after the talk, before anything else goes out (wish_send)
    out[0] = 0;
    if (live_busy()) {                          // no search beside a call: the rooms are grouped when it starts, not now
        xSemaphoreTake(s_mu, portMAX_DELAY);    // where, for the pill: "" for several rooms
        snprintf(s_voice.room, sizeof(s_voice.room), "%s", strchr(s_want, '|') ? "" : *s_want ? s_want : sd_room());
        xSemaphoreGive(s_mu);
        atomic_store(&s_silent, sd_silent(*s_want ? s_want : NULL));   // said while they can still turn it up
        // grouped that way already: the music is looked for now, and only its start waits (sonos_find_early). Known words need no search
        char now[SF_GROUP_MAX] = "";
        if (!for_test() && !*title && !wish_known()) sd_group_exact(s_want, now, sizeof(now));
        xSemaphoreTake(s_mu, portMAX_DELAY);
        snprintf(s_talk_group, sizeof(s_talk_group), "%s", now);
        xSemaphoreGive(s_mu);
        return;
    }
    if (!want_form(out, n)) return;
    if (!*s_want && sd_lead_better(NULL) == SD_LEAD_LOST) { snprintf(out, n, "Not played: the speakers didn't finish regrouping, so the music wasn't started."); return; }
    out[0] = 0;
    static sf_mark_t m;
    sd_join_hold(FIND_MS + 5000);
    bool ok = sd_mark(&m, NULL);
    for (int k = 0; !ok && k < 3; k++) ok = sd_mark(&m, NULL);   // what an order must change: worth asking again
    snprintf(group, sizeof(group), "%s", m.group);
    if (!*group) { snprintf(out, n, "The speakers didn't answer. Nothing changed."); return; }
    bool on = !strcmp(m.state, "PLAYING");
    snprintf(s_find_was, sizeof(s_find_was), "%s", on || !*m.state ? "?" : "");
    snprintf(s_find_group, sizeof(s_find_group), "%s", group);
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(s_voice.group, sizeof(s_voice.group), "%s", group);
    snprintf(s_voice.room, sizeof(s_voice.room), "%s", sd_room());
    xSemaphoreGive(s_mu);
    int idle = (int)((now_ms() - s_played_ms) / 60000);   // (from the start, if it wasn't seen playing)
    use_log("sonos find: before: %s, queue %u, %d songs; %s %d min", ok ? m.state : "not all of it answered", m.update, m.songs,
            on ? "playing," : s_played_ms ? "last seen playing here" : "not seen playing in", on ? 0 : idle);
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_mark_was = m;
    memset(&s_mark_is, 0, sizeof(s_mark_is));
    xSemaphoreGive(s_mu);
    s_pressed = false;
}
static void ready_look(char *out, size_t n)   // the search has found it: out "1" (s_voice.group), "0" not so now, "-" no answer
{
    char group[SF_GROUP_MAX];
    int in, all, r = 0;
    sd_ask_again();
    r = sd_lead_ok(group, sizeof(group));
    sd_with_lead(&in, &all);
    bool plays = false;
    if (r > 0 && for_test() && !sd_group_muted(&plays)) { r = 0; if (plays) sonos_test_person(); else sonos_test_lifted(); }   // the silent test's stays silent, and never goes over somebody's music
    if (r > 0 && for_test() && !sonos_test_going(group)) r = 0;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(s_voice.group, sizeof(s_voice.group), "%s", group);
    xSemaphoreGive(s_mu);
    snprintf(out, n, "%s", r > 0 ? "1" : r ? *s_apart_now ? "0" : "-" : "0");   // (one to ask about first: not without the leader's word)
    use_log("sonos find: the leader (%s) before the order: %s, %d of %d rooms with it, Wi-Fi %d dBm", sd_lead_wired() ? "wired" : "Wi-Fi",
            r > 0 ? "ready" : r ? "no answer" : "not ready", in, all, sync_rssi());
}
// ---- a finger's order (a Recent card, Now's playing again; 30 Dec: the Mac was asked first, its speaker was silent, and one
// call with no answer ended it). Straight to the speakers, then watched as a request by voice is (voice_watch)
static struct { unsigned n, asked; char id[12], room[48]; int64_t at; } s_tap;   // s_mu: the newest one. room: "" none known, where it played before
static atomic_bool s_tap_toast;              // it failed with Music closed: said once, unless Now's card says it
static bool s_tap_lost;                      // worker only: its rooms don't agree who leads, so nothing may start
static bool tap_took(void) { return by_list() && s_tap_sent == SD_PLAY_PLAYS; }
#define TAP_WAKE_MS 25000
// A finger's music where the room that starts by itself is among the rooms it is for: here's group as it is, or (here "") those a
// Recent played on. 1: it leads, by itself; 0: no such room there, all as before; -1: no leader was ready
static int first_form(const char *here)
{
    char tv[120];
    if (!*sd_first_name()) return 0;
    s_want[0] = s_apart_now[0] = s_take[0] = 0;
    s_unsure = s_gather = false;
    if (!*here && strchr(s_play_group, '|')) snprintf(s_want, sizeof(s_want), "%s", s_play_group);
    else if (!sd_select(*here ? here : s_play_room) || !sd_first_here(s_want, sizeof(s_want), true)) { s_want[0] = 0; return 0; }
    if (!sd_first_of(s_want)) { s_want[0] = 0; return 0; }
    snprintf(s_take, sizeof(s_take), "%s", *here ? here : "");   // (that room was chosen by hand)
    sd_form_t r = sd_form(s_want, "", s_take, false, false, tv, sizeof(tv));
    s_gather = r == SD_FORMED;
    if (s_gather) head_start();
    return s_gather ? 1 : -1;
}
static void first_quiet(void)                // Play on what the group on screen has loaded: the room that starts by itself takes the lead, and the others wait for it
{
    char tv[120];
    if (!*sd_first_name()) return;
    s_want[0] = s_apart_now[0] = s_take[0] = 0;
    s_unsure = s_gather = false;
    if (sd_first_here(s_want, sizeof(s_want), false)) sd_form(s_want, "", "", false, true, tv, sizeof(tv));
}
static sd_play_t tap_send(const char *id, const char *here, unsigned asked)
{
    static sf_mark_t m;
    bool on;
    memset(&m, 0, sizeof(m));
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_mark_was = m;                          // (an older order's says nothing about this one)
    xSemaphoreGive(s_mu);
    s_tap_sent = SD_PLAY_NOT_SENT;
    s_tap_lost = false;
    find_now(s_find_was, sizeof(s_find_was), &on);
    if (!on) s_find_was[0] = 0;
    sd_ask_again();                          // a finger's asks: not kept from it by an earlier miss
    if (!sd_ready() || !recent_uri_rooms(id) || !(*here || recent_quiet())) return SD_PLAY_NOT_SENT;
    const char *to = here;
    int first = sd_first_late() ? 0 : first_form(here);
    if (first < 0 || (*here && !first && !sd_first_late() && sd_lead_better(NULL) == SD_LEAD_LOST)) { s_tap_lost = true; return SD_PLAY_NOT_SENT; }
    if (first || sd_first_late()) to = sd_room();   // the leader sd_form made
    // what an order must change. Silent: nothing is sent into that, it is asked till it answers, or another press wants its turn
    for (int64_t t0 = now_ms(); !sd_mark(&m, NULL) && !*m.state && now_ms() - t0 < TAP_WAKE_MS && atomic_load(&s_asked) == asked;) {
        sd_ask_again();
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    if (!*m.state) return SD_PLAY_NOT_SENT;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_mark_was = m;
    xSemaphoreGive(s_mu);
    snprintf(s_find_group, sizeof(s_find_group), "%s", m.group);
    // the chosen room as it's grouped now; none known: where it played, with its old group
    s_sent_ms = now_ms();
    s_tap_sent = *to ? play_first(to) : sd_play(s_play_uri, s_play_meta, s_play_room, s_play_group);
    static const char *const SAID[] = { "not sent", "refused", "no answer to the list", "no answer to Play", "Play taken" };
    use_log("music tap: order: %s, before: %s, %d songs", SAID[s_tap_sent], m.ok ? m.state : "not known", m.songs);   // no names
    return s_tap_sent;
}
static void tap_failed(const char *why)      // Music's own line, or a word on the glass where neither its card nor Music is up
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(s_d->now.error, sizeof(s_d->now.error), "%s", why);
    s_d->now.ok = false;
    s_d->fresh_now = true;
    xSemaphoreGive(s_mu);
    if (!s_open) atomic_store(&s_tap_toast, true);
}
static void tap_order(const char *id, char *buf, char *out, size_t n)   // the second one
{
    char here[48];
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(here, sizeof(here), "%s", s_tap.room);
    xSemaphoreGive(s_mu);
    (void)buf;
    snprintf(out, n, "%d", (int)tap_send(id, here, atomic_load(&s_asked)));
}
static void tap_rest(char *out, size_t n)    // the list went in late: what comes after it, once
{
    s_tap_sent = sd_play_rest(s_mark_was.lead, s_mark_was.songs);
    use_log("music tap: its list went in late: %s", s_tap_sent == SD_PLAY_PLAYS ? "Play taken" : "no answer to Play");
    snprintf(out, n, "%d", (int)s_tap_sent);
}
static void lead_next(void)   // nothing was loaded: another of its rooms leads, before the same order goes out once more
{
    static char was[40];
    static sf_mark_t m;
    snprintf(was, sizeof(was), "%s", s_mark_was.lead);
    if (!*was) return;
    if (!s_order_unsure) sd_lead_failed(was);
    sd_lead_t r = sd_lead_better(was);
    memset(&m, 0, sizeof(m));                // LOST: no reading, so no second order (sf_again_no)
    for (int k = 0; r != SD_LEAD_LOST && k < 3 && !m.ok && !try_other(); k++) { sd_ask_again(); sd_mark(&m, was); }   // (its group's leader now, and its number: rooms have joined since)
    if (r == SD_LEAD_KEPT && !m.ok) {        // alone, or no better one: the same leader once more, its group's number as last heard
        if (!*m.group) return;
        snprintf(s_mark_was.group, sizeof(s_mark_was.group), "%s", m.group);
        m = s_mark_was;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_mark_was = m;                          // what the new leader has is what an order must change
    snprintf(s_voice.group, sizeof(s_voice.group), "%s", m.group);
    xSemaphoreGive(s_mu);
    snprintf(s_find_group, sizeof(s_find_group), "%s", m.group);
    sd_join_hold(FIND_MS + 5000);
}
static bool new_music(void)   // the ordered group's leader, read now (s_mark_is): it plays, and not what it had
{
    static sf_mark_t m;
    bool ok = sd_mark(&m, *s_mark_was.lead ? s_mark_was.lead : NULL);
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_mark_is = m;
    xSemaphoreGive(s_mu);
    if (tap_took() && ok && !strcmp(m.state, "PLAYING")) return true;   // that speaker took Play itself: the same station again looks no different
    if (s_mark_was.ok) return sf_new_music(&s_mark_was, &m);
    return ok && !strcmp(m.state, "PLAYING") && !*s_find_was;   // not read before: only where nothing played
}
static bool new_or_press(void)   // new_music; and if it was loaded and the leader stands still with it, twice in a row: Play, once an order
{
    static sf_mark_t seen;
    seen = s_mark_is;
    if (new_music()) { s_plays_ms = now_ms(); sd_first_plays(s_mark_is.pos); return true; }
    if (s_pressed || try_other() || (by_list() && s_tap_sent == SD_PLAY_ADDING)) return false;   // (a list that went in late: tap_rest)
    if (!sf_press_play(&s_mark_was, &seen, &s_mark_is, now_ms() - atomic_load(&s_order_ms))) return false;
    s_pressed = true;
    if (for_test()) {                              // the silent test's: only while every room says that it is muted
        bool plays = false;
        if (!sd_group_muted(&plays)) { if (!plays) sonos_test_lifted(); return false; }
        atomic_store(&s_test_pressed, true);
    }
    bool ok = sd_start(s_mark_is.lead);
    use_log("sonos find: it was loaded and stood still: Play sent once, %s", ok ? "taken" : sd_refused() ? "refused" : "no answer");
    return false;
}
#define HOLD_MS     20000         // one question stays open that long
#define HOLD_2ND_MS 2500          // no answer yet: a second one beside it, in case it was lost, and that one anew every HOLD_NEXT_MS
#define HOLD_NEXT_MS 6000
static struct { char lead[40]; int64_t at[SD_HOLDS]; } s_open_q;   // at: when it was asked, 0: none
static bool q_open(void) { return s_open_q.at[0] || s_open_q.at[1]; }
static void q_drop(void) { for (int i = 0; i < SD_HOLDS; i++) { sd_hold_drop(i); s_open_q.at[i] = 0; } }
static void q_ask(int i) { s_open_q.at[i] = sd_hold_ask(i, s_open_q.lead) ? now_ms() : 0; }
static bool lead_speaks(int wait_ms)
{
    if (q_open() && (strcmp(s_open_q.lead, s_mark_was.lead) || (s_open_q.at[0] ? s_open_q.at[0] : s_open_q.at[1]) < atomic_load(&s_order_ms))) q_drop();   // an older order's
    snprintf(s_open_q.lead, sizeof(s_open_q.lead), "%s", s_mark_was.lead);
    if (!s_quiet_at) s_quiet_at = now_ms();
    for (int64_t t0 = now_ms();;) {
        int64_t t = now_ms();
        if (!s_open_q.at[0] || t - s_open_q.at[0] >= HOLD_MS) q_ask(0);
        if (t - s_quiet_at >= HOLD_2ND_MS && (!s_open_q.at[1] || t - s_open_q.at[1] >= HOLD_NEXT_MS)) q_ask(1);
        int r = sd_hold_wait(100);
        if (r > 0) {
            if (now_ms() - s_quiet_at > 1000) s_quiet_ms += (int)(now_ms() - s_quiet_at);
            s_quiet_at = s_open_q.at[0] = s_open_q.at[1] = 0;
            return true;
        }
        if (r < 0) { q_drop(); return false; }     // it can't even be reached
        if (try_other()) { q_drop(); return false; }   // nobody waits for it any more
        if (now_ms() - t0 >= wait_ms || job_waits()) return false;   // they stay open meanwhile
    }
}
static bool lead_awake(int wait_ms)   // false: it answers nothing now, so it is loading, or away: nothing else is asked, nor decided
{
    if (!*s_mark_was.lead) return true;
    if (for_test() ? sd_awake(s_mark_was.lead) : lead_speaks(wait_ms)) return true;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    memset(&s_mark_is, 0, sizeof(s_mark_is));   // no reading
    xSemaphoreGive(s_mu);
    return false;
}
static void wish_plays(void);
static void voice_look(char *buf, char *out, size_t n)   // one short look at the leader; out: "Playing ..." if the new music plays now, else ""
{
    char group[SF_GROUP_MAX];
    out[0] = 0;
    sd_ask_again();
    if (!lead_awake(1500) || !new_or_press()) return;
    wish_plays();
    first_joins();
    if (sd_group_id(group, sizeof(group)) && !strcmp(group, s_mark_is.group) && direct_state(buf)) voice_now(out, n);
    if (strncmp(out, "Playing ", 8)) snprintf(out, n, "Playing now.");   // (Music shows another room meanwhile)
}
// How long the first room has, from its order: a direct start took a real one 5 s; one through Sonos' cloud can be silent for 19 s
// and more. Past it, or as soon as it says that it can't, the others play
#define FIRST_DIRECT_MS 12000
#define FIRST_CLOUD_MS  30000
static int first_left(void) { return (int)(atomic_load(&s_order_ms) + (by_list() ? FIRST_DIRECT_MS : FIRST_CLOUD_MS) - now_ms()); }
static void voice_heard(const char *room, char *buf, char *out, size_t n)   // Sonos took it: does the speaker play something new?
{
    bool on = false, fresh = false, there = !*room;
    int asked = 0, answered = 0, in, all;
    int64_t t0 = now_ms();
    static char state[20];                      // PSRAM (extram.lf)
    state[0] = 0;
    static const int QUIET_GAP[] = { 500, 500, 1000, 2000 };   // the longer it says nothing, the more rarely it is asked
    int quiet = 0;                              // how many times in a row it said nothing
    bool loads = true;                          // no answer, or it changes over: longer than a leader that just stands there
    while (!fresh && now_ms() - t0 < (loads && !job_waits() ? HEARD_QUIET_MS : HEARD_MS) && !try_other() && !(sd_first_waits() && first_left() <= 0) && !(quiet && !for_test() && job_waits())) {   // (another press: that one's turn)
        asked++;
        sd_ask_again();   // a speaker busy with new music may miss a question: asked on, not given up on (27 Dec, 5 PM)
        sd_miss_clear();
        if (!there) there = sd_select(room);
        bool wakes = lead_awake(sd_first_waits() && first_left() < 2500 ? first_left() : 2500), was_quiet = quiet > 0;
        fresh = wakes && new_or_press();
        bool got = s_mark_is.ok;
        quiet = got ? 0 : quiet + 1;
        loads = !got || !strcmp(s_mark_is.state, "TRANSITIONING");
        if (!got && asked <= HEARD_LOGS && (wakes || !q_open()))   // each one that got no answer, and why (27 Dec: 0 of 4, and nothing said why)
            use_log("sonos find: ask %d: %s", asked, *sd_miss() ? sd_miss() : there ? "no state" : "no such room");
        if (got) {
            answered++;
            on = !strcmp(s_mark_is.state, "PLAYING");
            snprintf(state, sizeof(state), "%s", s_mark_is.state);
            if (!fresh && sf_failed(&s_mark_was, &s_mark_is)) { use_log("sonos find: the speaker says that it couldn't play it"); break; }
        }
        if (got && by_list() && s_tap_sent == SD_PLAY_ADDING && s_mark_was.ok && s_mark_is.songs > s_mark_was.songs) break;   // its list is in after all: tap_rest
        if (!wakes && q_open()) continue;   // (it was waited for)
        if (!fresh && wakes && was_quiet) continue;   // it speaks again: looked at once more at once, so what stands still gets its Play
        if (!wakes) {                           // nor are the other rooms asked anything: they would ask the leader
            for (int64_t by = now_ms() + QUIET_GAP[quiet > 4 ? 3 : quiet - 1]; now_ms() < by && !try_other();) vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (!fresh && sd_join_step() < 0) vTaskDelay(pdMS_TO_TICKS(HEARD_GAP));   // the rooms that are still to join, meanwhile
        else if (!fresh) vTaskDelay(pdMS_TO_TICKS(HEARD_GAP / 3));
    }
    s_fast_until = now_ms() + FAST_POLL_MS;
    char group[SF_GROUP_MAX] = "";
    sd_with_lead(&in, &all);
    bool moved = !fresh && answered && sd_group_id(group, sizeof(group)) && strcmp(group, s_find_group);
    use_log("sonos find: listened %d ms, the speaker answered %d of %d: %s%s; %d ms after the order, %d of %d rooms in", (int)(now_ms() - t0), answered, asked,   // no names
            fresh ? "something new plays" : !answered ? "never" : on ? "plays what it did before" : *state ? state : "nothing",
            moved ? "; its group is another one now" : "", (int)(now_ms() - atomic_load(&s_order_ms)), in, all);
    if (fresh) { wish_plays(); first_joins(); }
    if (fresh) { if (direct_state(buf)) voice_now(out, n); if (strncmp(out, "Playing ", 8)) snprintf(out, n, "Playing now."); }
    else if (!answered) snprintf(out, n, "Sonos took it, but the speakers didn't answer, so it may or may not play. Don't say that it plays.");
    else if (on) snprintf(out, n, "Sonos took it, but %s still plays what it did before. It may already have been that, or it is slow to start.", sd_room());
    else snprintf(out, n, "Sonos took it, but %s isn't playing. Don't say that it plays.", sd_room());
}
// ---- the same words again (wishes_logic.h): what they led to before, straight to the speaker, no search. Learned from what the
// speaker says it was told to play, 15 s in and once more at 2 minutes: stopped or changed by then, and it is forgotten. Worker only
#define WISHES STORAGE_ROOT "/puffs/music_wishes.txt"
#define WISH_FIRST_MS 15000
#define WISH_KEEP_MS  (2 * 60 * 1000)
#define WISH_LATE_MS  (60 * 1000)            // no answer: asked again this long
static wi_all_t s_wi;                        // PSRAM (extram.lf)
static char s_wi_text[WI_TEXT];
static bool s_wi_read;
static struct { uint32_t words, uri, title; bool list, on, second; char id[12], lead[40]; int i; int64_t t0; } s_wish;   // uri, title: of what was picked, then of what plays
static atomic_llong s_wish_due;
#define OUT_KEEP_MS   (10 * 60 * 1000)       // an order sent in a talk: this long after it
static uint32_t name_of(const char *title) { char t[sizeof(s_d->rec[0].title)]; snprintf(t, sizeof(t), "%s", title); return sf_name(t, sizeof(t)); }
static void wishes_save(void)
{
    FILE *f = storage_ready() && wi_write(&s_wi, s_wi_text, sizeof(s_wi_text)) ? fopen(WISHES ".new", "w") : NULL;   // whole, or the old one stays
    if (!f) return;
    bool ok = fputs(s_wi_text, f) >= 0;
    ok = fclose(f) == 0 && ok;
    if (ok) { unlink(WISHES); rename(WISHES ".new", WISHES); }
}
static void wishes_load(void)
{
    FILE *f = !s_wi_read && storage_ready() ? fopen(WISHES, "r") : NULL;
    if (s_wi_read || !storage_ready()) return;
    s_wi_read = true;
    size_t n = f ? fread(s_wi_text, 1, sizeof(s_wi_text) - 1, f) : 0;
    if (f) fclose(f);
    s_wi_text[n] = 0;
    wi_read(&s_wi, s_wi_text);
}
static void wish_over(bool keep)             // what was asked for last: still what they want, or not
{
    atomic_store(&s_wish_due, 0);
    if (!s_wish.on) return;
    s_wish.on = false;
    if (keep) wi_note(&s_wi, s_wish.words, s_wish.uri, s_wish.title, !s_wish.list);
    else if (s_wish.list) wi_drop(&s_wi, s_wish.words, s_wish.uri, s_wish.title);
    if (keep || s_wish.list) wishes_save();
    use_log("music: same words next time: %s", keep ? "this again" : "not this");   // no names
}
static void wish_new(const char *query)      // another request, or the same one tried again
{
    wishes_load();
    wish_over(false);                        // within 2 minutes: that wasn't it
    memset(&s_wish, 0, sizeof(s_wish));
    if (!wi_else(query)) s_wish.words = sf_name(query, strlen(query));
}
static bool wish_known(void) { wi_one_t e[WI_EACH]; return wi_known(&s_wi, s_wish.words, e) > 0; }
static int wish_find(const char *query)      // 1: Recent still has what these words led to, and its turn has come
{
    static char said[sizeof(s_take_said)];   // PSRAM (extram.lf)
    wi_one_t e[WI_EACH];
    bool have[WI_EACH] = { false };
    char ids[WI_EACH][sizeof(s_wish.id)] = { "" }, title[sizeof(s_d->rec[0].title)], id[sizeof(s_wish.id)];
    if (recent_same(query, id, title, sizeof(title)) && recent_uri(id)) {
        snprintf(s_wish.id, sizeof(s_wish.id), "%s", id);
        s_wish.i = -1;
        use_log("music: just what Recent calls it: started without a search");
        return 1;
    }
    int n = wi_known(&s_wi, s_wish.words, e);
    if (!n || !s_mark_was.ok) return 0;      // (without a whole reading nobody could tell that nothing was loaded)
    xSemaphoreTake(s_mu, portMAX_DELAY);
    memcpy(said, s_take_said, sizeof(said));
    xSemaphoreGive(s_mu);
    if (wi_else(said)) { use_log("music: known words, but something else was asked for: searched"); return 0; }
    for (int k = 0; k < MAX_REC; k++) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        bool more = k < s_d->nrec;
        if (more) { snprintf(id, sizeof(id), "%s", s_d->rec[k].id); snprintf(title, sizeof(title), "%s", s_d->rec[k].title); }
        xSemaphoreGive(s_mu);
        if (!more) break;
        uint32_t t = name_of(title), u = recent_uri(id) ? sf_name(s_play_uri, sizeof(s_play_uri)) : 0;
        for (int i = 0; u && i < WI_EACH; i++) if (e[i].at && !have[i] && (e[i].uri == u || e[i].title == t)) { have[i] = true; snprintf(ids[i], sizeof(ids[i]), "%s", id); }
    }
    s_wish.i = wi_pick(&s_wi, s_wish.words, have);
    use_log("music: known words, %d of %d in Recent: %s", have[0] + have[1] + have[2], n, s_wish.i < 0 ? "searched, for something new" : "started without a search");
    if (s_wish.i < 0) return 0;
    snprintf(s_wish.id, sizeof(s_wish.id), "%s", ids[s_wish.i]);
    s_wish.uri = e[s_wish.i].uri;
    s_wish.title = e[s_wish.i].title;
    return 1;
}
static sd_play_t wish_send(void)             // the leader is ready (go_now): its order, once
{
    char group[SF_GROUP_MAX];
    s_tap_sent = SD_PLAY_NOT_SENT;
    if (!sd_group_id(group, sizeof(group)) || strcmp(group, s_find_group) || atomic_load(&s_asked) != atomic_load(&s_wish_asks) || !recent_uri(s_wish.id)) return s_tap_sent;
    s_sent_ms = now_ms();
    // sent in the talk already, and its answer got lost: again only if the leader (read just now, s_mark_was) surely has nothing of it
    bool out = s_out.at && !strcmp(s_out.id, s_wish.id) && s_sent_ms - s_out.at < OUT_KEEP_MS && !strcmp(s_out.was.lead, s_mark_was.lead) &&
               sf_again_no(&s_out.was, &s_mark_was, true, false, 0);
    if (out) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        s_mark_was = s_out.was;
        xSemaphoreGive(s_mu);
        s_tap_sent = s_out.r;
        s_sent_ms = s_out.at;
        atomic_store(&s_order_ms, s_out.at);
        atomic_store(&s_other_order_ms, s_out.at);
        use_log("music: it was sent in the talk already: only watched");
    } else s_tap_sent = play_first(sd_room());
    s_out.at = 0;
    if (s_tap_sent > SD_PLAY_REFUSED) { s_wish.list = true; wi_started(&s_wi, s_wish.words, s_wish.i); }
    else if (s_tap_sent == SD_PLAY_REFUSED && s_wish.i >= 0) wi_drop(&s_wi, s_wish.words, s_wish.uri, s_wish.title);   // it can't be played again: never tried again
    if (s_tap_sent != SD_PLAY_NOT_SENT) wishes_save();
    return s_tap_sent;
}
static void wish_plays(void)                 // what was asked for by name plays
{
    if (!s_wish.words || s_wish.on || s_try.id || for_test() || !*s_mark_is.lead) return;
    s_wish.on = true;
    s_wish.second = false;
    s_wish.list = s_wish.list && s_try.list;   // (what was searched for after it is another one)
    snprintf(s_wish.lead, sizeof(s_wish.lead), "%s", s_mark_is.lead);
    s_wish.t0 = now_ms();
    atomic_store(&s_wish_due, s_wish.t0 + WISH_FIRST_MS);
}
static void wish_look(void)                  // does it still play, and what is it? Only questions
{
    static sf_mark_t m;
    if (!s_wish.on) return;
    int64_t age = now_ms() - s_wish.t0;
    bool told = false;
    if (!live_busy()) {
        sd_mark(&m, s_wish.lead);
        if (*m.state && strcmp(m.state, "PLAYING") && strcmp(m.state, "TRANSITIONING")) { wish_over(false); return; }
        told = !strcmp(m.state, "PLAYING") && sd_enqueued_at(s_wish.lead, s_play_uri, sizeof(s_play_uri), s_play_meta, sizeof(s_play_meta));
    }
    if (!told) {                             // nobody knows: asked again for a while, then nothing is learned from it
        if (age < (s_wish.second ? WISH_KEEP_MS + WISH_LATE_MS : WISH_KEEP_MS)) atomic_store(&s_wish_due, now_ms() + 10000);
        else s_wish.on = false;
        return;
    }
    char title[96] = "", who[8], alb[8], art[8];
    sp_didl(s_play_meta, title, sizeof(title), who, sizeof(who), alb, sizeof(alb), art, sizeof(art));
    sp_device_text(title);
    uint32_t u = sf_name(s_play_uri, sizeof(s_play_uri)), t = name_of(title);
    if (!s_wish.second) {
        s_wish.second = true;
        s_wish.uri = u;
        s_wish.title = t;
        atomic_store(&s_wish_due, s_wish.t0 + WISH_KEEP_MS);
        return;
    }
    wish_over(u == s_wish.uri || (t && t == s_wish.title));
    post_job(J_RECENTS, NULL, NULL);         // it plays again only from Recent: there by the next time
}
static void voice_job(char *buf)
{
    static char action[12], said[FIND_ROOM_MAX], query[80], out[600];   // worker task only; PSRAM (extram.lf)
    xSemaphoreTake(s_mu, portMAX_DELAY);
    unsigned seq = s_voice.seq;
    int value = s_voice.value;
    snprintf(action, sizeof(action), "%s", s_voice.action);
    snprintf(said, sizeof(said), "%s", s_voice.room);
    snprintf(query, sizeof(query), "%s", s_voice.query);
    s_voice.group[0] = 0;
    atomic_store(&s_test_job, s_voice.test);
    xSemaphoreGive(s_mu);
    int64_t t0 = now_ms();
    bool skip = !strcmp(action, "next") || !strcmp(action, "previous"), less = false;   // less: a room to ask about left first
    atomic_store(&s_silent, false);
    if (!strcmp(action, "order")) { tap_order(query, buf, out, sizeof(out)); goto done; }
    if (!strcmp(action, "testover")) { sd_join_stop(); sd_join_hold(0); if (*said) { sd_select(said); direct_state(buf); } out[0] = 0; goto done; }   // (read again before Now shows it)
    if (!strcmp(action, "rest")) { tap_rest(out, sizeof(out)); goto done; }
    if (!strcmp(action, "wish?")) { snprintf(out, sizeof(out), "%d", wish_find(query)); goto done; }
    if (!strcmp(action, "wish")) { snprintf(out, sizeof(out), "%d", (int)wish_send()); goto done; }
    if (!strcmp(action, "shut")) { q_drop(); out[0] = 0; goto done; }
    if (!strcmp(action, "look")) { voice_look(buf, out, sizeof(out)); goto done; }
    if (!strcmp(action, "other")) {             // since a request failed: does something else play there now? Only reads
        sd_ask_again();
        bool on = new_music();
        if (!s_mark_was.ok) on = !s_had_music && !strcmp(s_mark_is.state, "PLAYING");   // (it played already as they asked: that is what they wanted changed)
        snprintf(out, sizeof(out), "%d", on);
        goto done;
    }
    if (!strcmp(action, "lead")) { lead_next(); out[0] = 0; goto done; }
    if (!strcmp(action, "others")) { snprintf(out, sizeof(out), "%d", first_over()); goto done; }
    if (!strcmp(action, "back")) { sd_first_back(); out[0] = 0; goto done; }
    if (!strcmp(action, "ready")) { ready_look(out, sizeof(out)); goto done; }
    if (!strcmp(action, "heard")) { voice_heard(said, buf, out, sizeof(out)); goto done; }   // before the check below: one missed answer ended the listening
    if (!strcmp(action, "include")) { bring_first(out, sizeof(out)); direct_state(buf); goto done; }
    // music by name needs only the rooms' names here: what each of them plays (a question or two for each) isn't waited for
    bool find = !strcmp(action, "find"), one = true, starts = *query && (find || !strcmp(action, "play"));
    if (find) {
        sd_ask_again();
        xSemaphoreTake(s_mu, portMAX_DELAY);
        memset(&s_mark_was, 0, sizeof(s_mark_was));   // the last request's
        s_had_music = !strcmp(s_d->now.state, "playing");
        xSemaphoreGive(s_mu);
        if (!for_test()) wish_new(query);
    }
    if (find ? !sd_refresh(false) : !sd_ready() || !direct_state(buf)) { snprintf(out, sizeof(out), "The speakers didn't answer. Nothing changed."); goto done; }
    s_want[0] = s_rooms_note[0] = s_first_out[0] = s_take[0] = 0;
    s_new_music = starts;
    if (starts && atomic_exchange(&s_take_fresh, false)) sd_take_new();
    const bool beside = !strcmp(action, "now") || !strcmp(action, "volume") || !strcmp(action, "louder") || !strcmp(action, "quieter");
    if (!beside || !(sd_first_waits() || sd_first_going())) {   // (the others still wait for the first room: a volume doesn't end that)
        sd_join_stop();
        sd_join_hold(0);
        s_gather = false;
    }
    if (starts || !strcmp(action, "play")) sd_first_new();
    if (*said == SR_AS_GROUPED) {
        bool take = said[1] == *SR_TAKE;
        if (take) memmove(said + 1, said + 2, strlen(said + 2) + 1);
        if (!sd_select(said + 1) || (!find && !direct_state(buf))) { snprintf(out, sizeof(out), "%s didn't answer. Nothing changed.", said + 1); goto done; }
        const char *names[SP_MAX_ZONES];
        int c = starts && take ? sd_names(names, SP_MAX_ZONES) : 0;
        for (int i = 0; i < c; i++) if (!strcmp(names[i], sd_room())) take_add(names, c, i, true);
    } else if (*said) {
        if (!want_rooms(said, &one, !strcmp(action, "find") || !strcmp(action, "play"), out, sizeof(out))) goto done;
        if (!starts) {                          // what plays there now: one room's group as it is, or each of the rooms
            char pick[40];
            snprintf(pick, sizeof(pick), "%.*s", (int)strcspn(s_want, "|"), s_want);
            if (!one && rooms_act(action, value, out, sizeof(out))) { direct_state(buf); goto done; }
            if (!sd_select(pick) || !direct_state(buf)) { snprintf(out, sizeof(out), "%s didn't answer. Nothing changed.", pick); goto done; }
            if ((skip || (!strcmp(action, "play") && one)) && !here_rooms(one ? pick : "", skip, &less, out, sizeof(out))) goto done;   // its group, as it is
            if ((less || (!strcmp(action, "play") && !one)) && !want_form(out, sizeof(out))) goto done;   // a request for the upstairs rooms: what is loaded there
        }
    }
    else if (skip || !strcmp(action, "find") || !strcmp(action, "play")) {
        if (!here_rooms("", skip, &less, out, sizeof(out))) goto done;
        if (!starts && less && !want_form(out, sizeof(out))) goto done;   // Play on what is loaded there
    }
    if (!strcmp(action, "now")) voice_now(out, sizeof(out));
    else if (starts && !*s_want && !*s_take && sd_tv_on())   // off a TV that is on only where they named that room
        snprintf(out, sizeof(out), "Not played: the TV is on in %s, so the music didn't start. Nothing changed.", sd_room());
    else if (find) {
        voice_find(query, buf, out, sizeof(out));
        if (!*out) goto done;                   // the search goes on now
    }
    else if (!strcmp(action, "play") && *query) voice_play(query, buf, out, sizeof(out));
    else if (!strcmp(action, "louder") || !strcmp(action, "quieter") || !strcmp(action, "volume")) {
        int had = s_d->now.volume, up = !strcmp(action, "louder");
        int want = strcmp(action, "volume") ? had + (up ? VOICE_STEP : -VOICE_STEP) : value, set = sp_vol_clamp(want, s_vol_cap);
        char v[24];
        if (strcmp(action, "volume")) snprintf(v, sizeof(v), "%d 0 %d", set, had);   // louder, quieter: in proportion
        else snprintf(v, sizeof(v), "%d", set);
        if (up && had >= VOL_CAP) snprintf(out, sizeof(out), "Not changed: %s is already at %d, and %d is as loud as Puffs goes.", sd_room(), had, VOL_CAP);
        else if (!sd_act("vol", v)) snprintf(out, sizeof(out), "The volume didn't change: the speakers didn't take it.");
        else snprintf(out, sizeof(out), "%s is at %d now (it was %d)%s.", sd_room(), set, had, want > set ? ", as loud as Puffs goes" : "");
    } else {
        static const char *const ACT[][3] = { { "play", "play", "Playing" }, { "pause", "pause", "Paused" },
                                              { "next", "next", "Skipped to the next one" }, { "previous", "prev", "Went back one" } };
        int i = 0;
        while (i < 4 && strcmp(action, ACT[i][0])) i++;
        if (i == 4) { snprintf(out, sizeof(out), "The speakers can't do that."); goto done; }
        if (!i && !*s_want && sd_first_here(s_want, sizeof(s_want), false) && !want_form(out, sizeof(out))) goto done;   // (only where a room starts by itself)
        bool ok = sd_act(ACT[i][1], NULL);
        if (ok) sd_first_plays(NULL);
        if (!ok && !i && sd_nothing_loaded()) snprintf(out, sizeof(out), "Nothing is loaded in %s. Ask what they'd like: anything played recently can be started by name.", sd_room());
        else if (ok) snprintf(out, sizeof(out), "%s in %s.", ACT[i][2], sd_room());
        else snprintf(out, sizeof(out), "That didn't work: %s.", sd_refused() ? "the speakers refused it" : "the speakers didn't answer");
    }
    direct_state(buf);   // the Music app shows it too
done:
    if (!strncmp(out, "Started ", 8) || !strncmp(out, "Playing ", 8) || !strncmp(out, "Skipped ", 8) || !strncmp(out, "Went back ", 10)) first_joins();
    else if (*out && !atomic_load(&s_out_ms) && (!strcmp(action, "find") || !strcmp(action, "play") || skip || !strcmp(action, "pause"))) sd_first_back();   // nothing was started
    if (*s_rooms_note && (!strncmp(out, "Started ", 8) || !strncmp(out, "Playing ", 8) || !strncmp(out, "Sonos took it", 13))) {
        strlcat(out, s_rooms_note, sizeof(out));
        s_rooms_note[0] = 0;
    }
    if (!strcmp(action, "find") || !strcmp(action, "play")) if (!strncmp(out, "Started ", 8) || !strncmp(out, "Playing ", 8)) offer_ask(out, sizeof(out));
    if (skip && less && (!strncmp(out, "Skipped ", 8) || !strncmp(out, "Went back ", 10))) offer_ask(out, sizeof(out));
    if (strcmp(action, "now") && (!strncmp(out, "Started ", 8) || !strncmp(out, "Playing ", 8))) {   // 29 Dec: six rooms at 0, and nobody said
        char names[120];
        int of, muted, zero = sd_zero(*s_want ? s_want : NULL, &of, &muted, names, sizeof(names));
        xSemaphoreTake(s_mu, portMAX_DELAY);
        ma_zero(s_zero_line, sizeof(s_zero_line), zero, of, names);
        xSemaphoreGive(s_mu);
        if (zero) use_log("sonos find: it plays; at 0 or muted: %d of %d rooms (%d muted)", zero, of, muted);
        if (zero && zero == of) {
            atomic_store(&s_silent, true);
            strlcat(out, SILENT_NOW, sizeof(out));
        }
    }
    ESP_LOGI(TAG, "by voice: %s in %d ms", action, (int)(now_ms() - t0));
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool mine = seq == s_voice.seq;   // (not given up on)
    if (mine) snprintf(s_voice.text, sizeof(s_voice.text), "%s", out);
    xSemaphoreGive(s_mu);
    if (mine) xSemaphoreGive(s_voice_done);
    if (!strcmp(action, "heard") && !strncmp(out, "Playing ", 8) && recents_learn() && recents_from_card(buf)) {   // new music, the Mac off: in Recent
        recents_keep(buf, false);
        recents_show(buf);
    }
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
    s_voice.test = s_test_task && xTaskGetCurrentTaskHandle() == s_test_task;
    xSemaphoreGive(s_mu);
    job_t j = { .k = J_VOICE };
    if (xQueueSendToFront(s_q, &j, pdMS_TO_TICKS(500)) != pdTRUE) { xSemaphoreGive(s_voice_one); snprintf(text, n, "The speakers are busy. Try again in a moment."); return false; }
    bool ok = xSemaphoreTake(s_voice_done, pdMS_TO_TICKS(!strcmp(action, "heard") || !strcmp(action, "order") || !strcmp(action, "wish") || !strcmp(action, "find") ? HEARD_WAIT_MS : VOICE_WAIT_MS)) == pdTRUE;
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
// ---- how the latest request goes, for its card in Messages (music.h)
static atomic_uint s_ask;                    // number << 8 | music_ask_t: one word, so the screen never sees half of it
static char s_ask_room[FIND_ROOM_MAX], s_ask_query[FIND_QUERY_MAX];   // s_mu: for one more try
static unsigned s_ask_words;                 // s_mu: whose those are
static const char *_Atomic s_ask_why = "";
const char *music_ask_why(void) { return atomic_load(&s_ask_why); }
void music_ask_zero(char *out, size_t n) { xSemaphoreTake(s_mu, portMAX_DELAY); snprintf(out, n, "%s", s_zero_line); xSemaphoreGive(s_mu); }
static atomic_bool s_hurry;                  // Play was pressed while it waits to try again: now, then
static atomic_llong s_ask_end;               // when the latest one ended without playing (now_ms), 0: it didn't
unsigned music_ask_status(music_ask_t *state) { unsigned a = atomic_load(&s_ask); *state = (music_ask_t)(a & 0xFF); return a >> 8; }
static unsigned ask_new(void) { unsigned n = ((atomic_load(&s_ask) >> 8) + 1) & 0xFFFFFF; if (!n) n = 1; atomic_store(&s_ask, n << 8 | MUSIC_ASK_SEARCHING); return n; }
static void ask_set(unsigned number, music_ask_t to)   // an older request says nothing any more; a cancelled one only that it plays after all
{
    if (!number) return;                     // a finger's: it has no card
    unsigned a = atomic_load(&s_ask);
    do if (a >> 8 != number || ((a & 0xFF) == MUSIC_ASK_CANCELLED && to != MUSIC_ASK_PLAYING && to != MUSIC_ASK_SILENT)) return;
    while (!atomic_compare_exchange_weak(&s_ask, &a, number << 8 | to));
}
static void ask_cancelled(void)
{
    music_ask_t st;
    unsigned n = music_ask_status(&st);
    if (st >= MUSIC_ASK_WAITING && st <= MUSIC_ASK_RETRYING) ask_set(n, MUSIC_ASK_CANCELLED);
}
static atomic_uint s_req_asked;              // s_asked as the latest request began: another number, and a pause or another wish has come since
static atomic_bool s_careful;                // "play" brings a failed one back: only if nothing else has started to play meanwhile
static bool ask_again(unsigned number, bool careful)
{
    unsigned a = atomic_load(&s_ask);
    if (!number || a >> 8 != number || ((a & 0xFF) != MUSIC_ASK_NOT_STARTED && (a & 0xFF) != MUSIC_ASK_CANT_TELL)) return false;
    if (!atomic_compare_exchange_strong(&s_ask, &a, number << 8 | MUSIC_ASK_SEARCHING)) return false;   // two taps: one try
    char room[FIND_ROOM_MAX], query[FIND_QUERY_MAX];
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(room, sizeof(room), "%s", s_ask_room);
    snprintf(query, sizeof(query), "%s", s_ask_query);
    xSemaphoreGive(s_mu);
    atomic_store(&s_req_asked, atomic_load(&s_asked));
    atomic_store(&s_careful, careful);
    sonos_find_later(room, query);           // music_later_tick starts it, after a call if one is on
    ask_set(number, MUSIC_ASK_WAITING);
    return true;
}
bool music_ask_again(unsigned number) { return ask_again(number, false); }   // that card itself was tapped
// ---- the home pill for music asked for in a call that waits for its end (27 Dec: closing Messages
// seemed to cancel it, and nothing showed that it went on). An accepted request outlives Messages and the call; only
// "never mind" / pause, or a tap on the pill, lets it go. Questions still end with Messages (main.c).
#define PILL_DONE_MS   6000                // "Playing" this long
#define PILL_FAIL_MS   9000                // a plain error this long
#define PILL_GONE_MS   (150 * 1000)        // the call long over and nothing ran: sonos_find let it go (LATER_KEEP_MS)
enum { PILL_OFF, PILL_WAIT, PILL_SHOWN };
static atomic_int s_pill;                  // PILL_WAIT: the request waits or runs; PILL_SHOWN: how it went, till s_pill_until
static atomic_bool s_let_go;               // cancelled while it was being started: no word about it any more
static atomic_bool s_pill_tap;             // tapped (LVGL's task); the main task acts on it
static int64_t s_pill_until, s_pill_over;  // the main task's
static char s_pill_text[64];               // s_mu: what it says; the card in Messages says it instead while it shows
static void (*s_pill_cb)(void);
static atomic_bool s_pill_hid;
static bool s_pill_room;                   // s_mu: ... and it's only where it plays
static void pill_say_as(const char *text, bool room, void (*tap)(void))   // any task
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(s_pill_text, sizeof(s_pill_text), "%s", text ? text : "");
    s_pill_cb = tap;
    s_pill_room = room;
    xSemaphoreGive(s_mu);
    if (!atomic_load(&s_pill_hid) || !text) ui_status_music(text, room, tap);
}
static void pill_say(const char *text, void (*tap)(void)) { pill_say_as(text, false, tap); }
static void pill_hide(bool on)             // the main task
{
    if (atomic_exchange(&s_pill_hid, on) == on) return;
    char t[64];
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(t, sizeof(t), "%s", s_pill_text);
    void (*cb)(void) = s_pill_cb;
    bool room = s_pill_room;
    xSemaphoreGive(s_mu);
    ui_status_music(on || !*t ? NULL : t, room, on ? NULL : cb);
}
static void pill_tapped(void) { atomic_store(&s_pill_tap, true); }
static void pill_wait(void)                // any task. No room: the badge says music, and the top of the round glass holds a word or two
{
    atomic_store(&s_pill, PILL_WAIT);
    pill_say("Starting\xE2\x80\xA6\nStarting", pill_tapped);
}
static void pill_again(void)               // any task: a second and last try; a tap lets it go
{
    if (for_test()) return;
    atomic_store(&s_pill, PILL_WAIT);
    pill_say("Retrying\xE2\x80\xA6\nRetrying", pill_tapped);
}
static void pill_off(void) { atomic_store(&s_pill, PILL_OFF); pill_say(NULL, NULL); }
// "never mind", pause, the Mac's drop or the pill's tap: what waits for the call's end won't start. true: one waited
bool music_later_cancel(void)
{
    bool was = sonos_find_later_drop();
    atomic_fetch_add(&s_asked, 1);          // and an order already out is not sent again
    atomic_store(&s_let_go, true);
    ask_cancelled();
    if (was || atomic_load(&s_pill) == PILL_WAIT) pill_off();
    if (was) use_log("sonos find: the one that waited was cancelled");
    return was;
}
bool music_later_waiting(void) { return atomic_load(&s_pill) == PILL_WAIT; }

// said: the rooms as asked for, or "@Den": Den's group as it is.
static void voice_wait(const char *said, const char *query, char *text, size_t n)   // no search beside a call: once it is over
{
    if (for_test()) { snprintf(text, n, "A talk began."); return; }   // the silent test never comes back after it
    atomic_store(&s_careful, false);
    char group[SF_GROUP_MAX];
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(group, sizeof(group), "%s", s_talk_group);
    s_talk_group[0] = 0;
    xSemaphoreGive(s_mu);
    sonos_find_later(said, query);
    sonos_find_early(group);
    pill_wait();
    if (*said == SR_AS_GROUPED) said += 1 + (said[1] == *SR_TAKE);
    snprintf(text, n, "Not playing yet. Puffs looks for it and starts it%s%s by itself as soon as this call ends, and the call ends "
             "by itself if they say no more. Say only: I'll start it. Never say that it plays, or that it was found.", *said ? " in " : "", said);
    offer_ask(text, n);
}
// ---- an order Sonos took, until it plays: 15 s of listening, then short looks, so taps and calls go ahead between them.
// If the leader answers again, stopped, with just what it had before, the same request goes out once more, never twice
static bool try_look(char *text, size_t n)   // true: the new music plays. Else s_try.no: why no second order, NULL: it may go
{
    static char said[600];                  // PSRAM (extram.lf)
    static sf_mark_t was, is;
    bool ok = !try_other() && voice_ask("look", "", "", 0, said, sizeof(said));
    if (ok && plays(said)) { snprintf(text, n, "%s", said); s_try.no = "it plays"; return true; }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    was = s_mark_was;
    is = s_mark_is;
    xSemaphoreGive(s_mu);
    is.ok &= ok;
    s_try.no = sf_again_no(&was, &is, s_try.started, try_other(), now_ms() - s_try.at);
    static const char *told;
    static int64_t told_at;                 // once for each reason of a try, not every look
    if (told_at != s_try.at || told != s_try.no) {
        told = s_try.no;
        told_at = s_try.at;
        use_log("sonos find: look, %d s after the order: %s, queue %u, was %u, %d songs: %s", (int)((now_ms() - s_try.at) / 1000),
                is.ok ? is.state : "not all of it answered", is.update, was.update, is.songs, s_try.no ? s_try.no : "as before the order");
    }
    return false;
}
static char *s_try_text;
static size_t s_try_n;
static bool try_still_ok(void)               // the second order's last look
{
    for (int k = 0;; k++) {                  // found already: an answer that got lost doesn't cost a whole new search
        if (try_look(s_try_text, s_try_n)) return false;
        int64_t age = now_ms() - s_try.at;   // begun in time, and only the search took it past that: that much later is fine
        if (age > SF_AGAIN_MS && age < SF_AGAIN_MS + FIND_MS) s_try.no = sf_again_no(&s_mark_was, &s_mark_is, s_try.started, try_other(), SF_AGAIN_MS);
        if (!s_try.no) break;
        if (k == 2 || s_mark_is.ok || try_other() || age > SF_AGAIN_MS + FIND_MS) return false;
    }
    if (!for_test()) return true;
    char said[SF_GROUP_MAX], group[SF_GROUP_MAX];   // the silent test's: every room still muted, and on record, as before the first
    if (!voice_ask_at("ready", "", "", 0, said, sizeof(said), group, NULL) || *said != '1') { s_try.no = "not all of it is ready any more"; return false; }
    return true;
}
static find_t tap_again(const char *id)      // the same order once more, straight to the speakers
{
    char said[12];
    if (!try_still_ok()) return FIND_DROPPED;
    if (!voice_ask("order", "", id, 0, said, sizeof(said))) return FIND_UNSURE;
    int r = atoi(said);
    return r == SD_PLAY_NOT_SENT || r == SD_PLAY_REFUSED ? FIND_FAILED : r == SD_PLAY_PLAYS ? FIND_STARTED : FIND_UNSURE;
}
// The room that starts by itself doesn't: its time is over, it says that it can't, or it stands there with nothing new. Not when
// somebody has paused it since, or another one leads it by now
static bool first_gives_up(void)
{
    static sf_mark_t was, is;
    if (for_test() || !sd_first_waits() || try_other()) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    was = s_mark_was;
    is = s_mark_is;
    xSemaphoreGive(s_mu);
    if (is.ok && was.ok && (strcmp(is.lead, was.lead) || (!strcmp(is.state, "PAUSED_PLAYBACK") && strcmp(was.state, "PAUSED_PLAYBACK")))) return false;
    if (is.ok && was.ok && sf_failed(&was, &is)) return true;
    if (is.ok && !strcmp(is.state, "PLAYING")) return false;   // (still what it played before)
    return first_left() <= 0 || !s_try.no;
}
static bool others_ok(void) { return !try_other(); }
static find_t others_play(const char *id, const char *query, char moved[SF_GROUP_MAX])   // the same music, once, by another of the rooms
{
    char said[12];
    if (!voice_ask_at("others", "", "", 0, said, sizeof(said), moved, NULL) || *said != '1') return FIND_FAILED;
    find_t r = FIND_FAILED;
    for (int k = 0; k < 3 && r != FIND_STARTED && r != FIND_UNSURE && !try_other(); k++) {
        if (k) vTaskDelay(pdMS_TO_TICKS(1000 * k));
        if (id || s_try.list) {
            int how = voice_ask(id ? "order" : "wish", "", id ? id : "", 0, said, sizeof(said)) ? atoi(said) : SD_PLAY_UNSURE;
            r = how == SD_PLAY_PLAYS ? FIND_STARTED : how > SD_PLAY_REFUSED ? FIND_UNSURE : FIND_FAILED;
            if (r != FIND_FAILED) atomic_store(&s_order_ms, s_sent_ms);
            else if (query) s_try.list = false;   // looked for by its name then
        } else r = sonos_find_if(query, moved, FIND_MS, others_ok);
    }
    return r;
}
// id: a finger's Recent (query NULL), its first order sent by the worker already; else what was asked for by name
static const char *order_watch(const char *id, const char *query, const char *group, const char *where, bool started, bool list, unsigned asked, int64_t at, char *text, size_t n)
{
    bool again = false, answered, rest = false;
    char moved[SF_GROUP_MAX];
    while (atomic_exchange(&s_watching, true)) vTaskDelay(pdMS_TO_TICKS(100));   // an older order's: it sees this press, and goes
    int64_t from = now_ms();
    s_try.id = id;
    s_try.list = list;
    if (id) s_try.number = 0;               // no card in Messages for it
    s_try.asked = asked; s_try.at = at; s_try.started = started; s_try.no = NULL;
    s_try_text = text; s_try_n = n;
    s_order_unsure = !started;
    if (id) { atomic_store(&s_order_ms, at); atomic_store(&s_other_order_ms, at); }   // (one by name: as it went out)
    if (id) s_pressed = false;
    int sends = 1, tries = 0;
    bool direct = by_list(), pressed = false;
    int64_t first = direct ? s_sent_ms : at;
    s_quiet_at = 0;
    s_quiet_ms = 0;
    if (!id) atomic_store(&s_ask_why, "");
    ask_set(s_try.number, MUSIC_ASK_LISTENING);
    voice_ask("heard", where, "", 0, text, n);
    answered = !strstr(text, "speakers didn't answer");
    while (!plays(text) && !try_other() && (now_ms() - from < WATCH_MS || (!again && s_mark_was.ok && !s_mark_is.ok && now_ms() - at < SF_AGAIN_MS))) {   // (no whole reading yet: as long as a second order may go)
        if (try_look(text, n)) break;
        answered |= s_mark_is.ok;
        if (by_list() && !rest && s_mark_was.ok && s_mark_is.ok && s_mark_is.songs > s_mark_was.songs && s_tap_sent == SD_PLAY_ADDING
            && !strcmp(s_mark_is.lead, s_mark_was.lead) && strcmp(s_mark_is.state, "PLAYING") && !try_other()) {
            rest = true;                     // the speaker took its list after all, later than anyone waited: no second one
            char said[12];
            voice_ask("rest", "", "", 0, said, sizeof(said));
            from = now_ms();
            voice_ask("heard", where, "", 0, text, n);
            continue;
        }
        const bool over = !again && !rest && first_gives_up();
        if (over) {
            again = true;
            if (id) s_play_again = true;
            ask_set(s_try.number, MUSIC_ASK_RETRYING);
            find_t r = others_play(id, query, moved);
            sd_join_hold(0);
            use_log("music: first room: the others' order: %s, %d s after the first", r == FIND_STARTED ? "taken" : r == FIND_UNSURE ? "sent, no answer" : "not sent", (int)((now_ms() - at) / 1000));
            if (r != FIND_STARTED && r != FIND_UNSURE) break;
            sends++;
            if (s_try.id || !s_try.list) { atomic_store(&s_order_ms, now_ms()); atomic_store(&s_other_order_ms, now_ms()); }
            s_order_unsure = r == FIND_UNSURE;
            direct = by_list();
            pressed |= s_pressed;
            s_pressed = false;
            from = now_ms();
            voice_ask("heard", "", "", 0, text, n);
            answered |= !strstr(text, "speakers didn't answer");
            continue;
        }
        if (!s_try.no && !again && !rest) {
            again = true;
            use_log("sonos find: first try: nothing changed; trying once more, %d s after the order", (int)((now_ms() - at) / 1000));
            if (id) s_play_again = true;
            else pill_again();
            ask_set(s_try.number, MUSIC_ASK_RETRYING);
            char to[SF_GROUP_MAX], said[8];
            if (voice_ask_at("lead", "", "", 0, said, sizeof(said), to, NULL) && *to) group = strcpy(moved, to);
            find_t r = id ? tap_again(id) : sonos_find_if(query, group, FIND_MS, try_still_ok);
            sd_join_hold(0);
            use_log("sonos find: second try: %s", r == FIND_STARTED ? "Sonos took it" : r == FIND_UNSURE ? "sent, no answer" : r == FIND_DROPPED ? s_try.no : "not sent");
            if (r != FIND_STARTED && r != FIND_UNSURE) {
                if (id || r == FIND_NOT_FOUND || now_ms() - s_req_ms > KEEP_MS || ++tries > 3) break;
                again = false;               // it never went out: it may, a little later
                if (r != FIND_DROPPED) atomic_store(&s_ask_why, "Waiting for Sonos");
                vTaskDelay(pdMS_TO_TICKS(WATCH_GAP_MS * tries));
                continue;
            }
            s_try.list = false;              // (the second one was searched for)
            sends++;
            atomic_store(&s_order_ms, now_ms());
            if (!for_test()) atomic_store(&s_other_order_ms, atomic_load(&s_order_ms));
            s_order_unsure = r == FIND_UNSURE;
            direct = by_list();
            pressed |= s_pressed;
            s_pressed = false;
            atomic_store(&s_ask_why, "");
            from = now_ms();
            voice_ask("heard", where, "", 0, text, n);
            answered |= !strstr(text, "speakers didn't answer");
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(WATCH_GAP_MS));
    }
    use_log("sonos find: %s try: %s, %d s after the first order", sends > 1 ? "second" : "only", plays(text) ? "it plays" : try_other() ? "left, something else was asked for"
            : answered ? "it didn't start" : "the leader never answered", (int)((now_ms() - at) / 1000));
    if (plays(text)) use_log("music: order to playing: %d ms, %s, %d order%s; the speaker said nothing for %d ms; Play needed: %s", (int)(s_plays_ms - first),   // no names
                             direct ? "direct" : "cloud", sends, sends > 1 ? "s" : "", s_quiet_ms, pressed || s_pressed ? "yes" : "no");
    if (q_open()) { char said[8]; voice_ask("shut", "", "", 0, said, sizeof(said)); }   // given up, or left: no question stays open
    s_try.left = !plays(text) && try_other();
    s_try.id = NULL;
    s_try.list = false;
    atomic_store(&s_watching, false);
    if (again && !id && !atomic_load(&s_later_busy)) pill_off();   // (after a call, the pill says how it went: pill_tick)
    return answered ? "That music didn't start" : "Can't tell if it plays";
}
static const char *voice_watch(const char *query, const char *group, const char *where, bool started, bool list, unsigned asked, int64_t at, char *text, size_t n)
{
    return order_watch(NULL, query, group, where, started, list, asked, at, text, n);
}

// ---- a finger's order after it went out (s_tap): its own task, so Now or Music may close and the worker goes on
static bool s_tap_on;                        // s_mu: the task runs
static void tap_say(unsigned n, int res, const char *why)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (n == s_tap.n) {                      // (a newer tap's result is its own)
        snprintf(s_play_why, sizeof(s_play_why), "%s", why);
        s_play_again = false;
        s_play_res = res;
    }
    xSemaphoreGive(s_mu);
}
static void tap_task(void *arg)
{
    (void)arg;
    static char text[600];                   // PSRAM (extram.lf)
    for (bool more = true; more;) {
        char id[12], why[48] = "";
        xSemaphoreTake(s_mu, portMAX_DELAY);
        unsigned n = s_tap.n, asked = s_tap.asked;
        int64_t at = s_tap.at;
        snprintf(id, sizeof(id), "%s", s_tap.id);
        xSemaphoreGive(s_mu);
        const char *how = order_watch(id, NULL, s_find_group, "", true, false, asked, at, text, sizeof(text));
        bool on = plays(text), other = !on && s_try.left;
        if (!on && !other) {
            if (!strcmp(how, "Can't tell if it plays")) snprintf(why, sizeof(why), "%.30s didn't answer", sd_room());
            else snprintf(why, sizeof(why), "It didn't start");
        }
        use_log("music tap: %s, %d s after it", on ? "it plays" : other ? "left, something else was asked for" : *why && *how == 'C' ? "the speaker didn't answer" : "it didn't start",
                (int)((now_ms() - at) / 1000));
        tap_say(n, on ? 1 : other ? 2 : -1, why);
        if (!on && !other) {
            s_fast_until = 0;
            tap_failed(why);
            if (*sd_first_name()) { char t[8]; voice_ask("back", "", "", 0, t, sizeof(t)); }
        }
        post_job(J_RECENTS, NULL, NULL);
        xSemaphoreTake(s_mu, portMAX_DELAY);
        more = s_tap.n != n;
        s_tap_on = more;
        xSemaphoreGive(s_mu);
    }
    vTaskDeleteWithCaps(NULL);
}
static void tap_watch(const char *id, const char *here, unsigned asked, int64_t at)   // the worker: its order went out, how it goes is watched
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_tap.n++;
    s_tap.asked = asked;
    s_tap.at = at;
    snprintf(s_tap.id, sizeof(s_tap.id), "%s", id);
    snprintf(s_tap.room, sizeof(s_tap.room), "%s", here);
    bool make = !s_tap_on;
    unsigned n = s_tap.n;
    s_tap_on = true;
    xSemaphoreGive(s_mu);
    s_fast_until = now_ms() + FAST_POLL_MS;  // the new song's name and art, soon
    if (!make || xTaskCreateWithCaps(tap_task, "musictap", 10240, NULL, 4, NULL, MALLOC_CAP_SPIRAM) == pdPASS) return;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_tap_on = false;
    xSemaphoreGive(s_mu);
    tap_say(n, s_tap_sent == SD_PLAY_PLAYS ? 1 : -1, s_tap_sent == SD_PLAY_PLAYS ? "" : "It didn't start");   // nobody can watch: what the speaker said
}
static void tap_play(const char *id, unsigned asked, char *buf)   // the worker, a Recent card or Now's playing again
{
    char here[48], enc[100], path[224];
    int64_t at = now_ms();
    here_room(here, sizeof(here));
    s_play_again = false;
    sd_join_stop();
    sd_join_hold(0);
    sd_first_new();
    sd_play_t r = tap_send(id, here, asked);
    if (atomic_load(&s_asked) != asked && r == SD_PLAY_NOT_SENT) {   // another press since: that one's turn
        xSemaphoreTake(s_mu, portMAX_DELAY);
        unsigned k = ++s_tap.n;
        xSemaphoreGive(s_mu);
        if (uxQueueMessagesWaiting(s_q)) tap_say(k, 2, "");
        return;
    }
    if (r > SD_PLAY_REFUSED) { tap_watch(id, here, asked, at); return; }
    sd_first_back();                         // nothing was started there
    char why[48];
    int n = -1;
    bool played = false, unsure = false;
    if (!s_tap_lost) {
        // nothing plays by this order, and nothing will: the Mac, whose way to the speakers is another one; refused, it also has
        // the matching Sonos Favorite
        url_encode(enc, sizeof(enc), here);
        snprintf(path, sizeof(path), "/music/play?id=%s%s%s", id, *here ? "&room=" : "", enc);
        n = request_to(path, HTTP_METHOD_POST, buf, MBUF, 8000, true);
        played = n > 0 || s_last_status == 200;
        unsure = !played && !s_last_status;
        use_log("music tap: the Mac was asked instead: %s", played ? "it plays" : unsure ? "no answer" : "it couldn't");
        if (n > 0) parse_summary(buf);
    }
    if (unsure) { s_tap_sent = SD_PLAY_UNSURE; tap_watch(id, here, asked, at); return; }   // it may still start
    xSemaphoreTake(s_mu, portMAX_DELAY);
    unsigned k = ++s_tap.n;
    xSemaphoreGive(s_mu);
    if (s_tap_lost) snprintf(why, sizeof(why), "Rooms still regrouping");
    else if (r == SD_PLAY_NOT_SENT && *here) snprintf(why, sizeof(why), "%.30s didn't answer", here);
    else snprintf(why, sizeof(why), "Sonos can't play it");
    s_fast_until = now_ms() + FAST_POLL_MS;
    tap_say(k, played ? 1 : -1, played ? "" : why);
    if (!played) tap_failed(why);
    post_job(J_RECENTS, NULL, NULL);
}

// The screen's words when it doesn't play and nobody listens any more (nav_toast: about 23 letters fit the glass)
static bool gone_on(unsigned asks) { return atomic_load(&s_asked) != asks; }   // something else was asked for, or a pause
static struct { unsigned asks; char group[SF_GROUP_MAX]; bool moved, held; void *by; } s_go;   // by: whose it is. One that waited for a call's end may still search as a new one begins
static bool go_now(void)                     // found, and nothing started yet: the leader leads, and its group is the one that was searched for
{
    static char said[8], group[SF_GROUP_MAX];
    if (s_go.by != (void *)xTaskGetCurrentTaskHandle()) return false;   // a newer request has taken over: the older one's order never goes out
    s_go.moved = s_go.held = false;
    if (now_ms() - s_req_ms > KEEP_MS + 10000) { s_go.held = true; return false; }   // nobody expects it any more
    for (int k = 0; !gone_on(s_go.asks); k++) {
        if (!voice_ask_at("ready", "", "", 0, said, sizeof(said), group, NULL)) said[0] = 0;
        if (s_go.by != (void *)xTaskGetCurrentTaskHandle() || gone_on(s_go.asks)) break;   // while it was asked
        if (*said == '1' && strcmp(group, s_go.group)) { s_go.moved = true; use_log("sonos find: its group has another number now: found again for that one"); return false; }
        if (*said == '1' || (*said == '-' && !for_test())) {   // (the silent test's only with every mute read and the order on record: ready_look)
            int64_t t = now_ms();
            atomic_store(&s_order_ms, t);
            if (!for_test()) atomic_store(&s_other_order_ms, t);   // (the silent test's: music_test_leaves)
            return true;
        }   // (no answer at home says nothing about Sonos' own way there)
        if (k == (*said ? 2 : 4)) break;
        vTaskDelay(pdMS_TO_TICKS(400));
    }
    s_go.held = true;
    return false;
}
// The same words as before: what they led to goes to the speaker at once. *list: that order is out (or its group has another number), else search
static find_t wish_go(const char *query, bool *list)
{
    char said[12];
    atomic_store(&s_wish_asks, s_go.asks);
    if (!voice_ask("wish?", "", query, 0, said, sizeof(said)) || *said != '1') return FIND_NOT_FOUND;
    for (int64_t by = now_ms() + WISH_READY_MS; !go_now();) {   // the rooms have had no search's time to join yet
        if (s_go.moved) { *list = true; return FIND_DROPPED; }
        if (now_ms() > by || gone_on(s_go.asks) || live_busy()) return FIND_NOT_FOUND;
    }
    bool ok = voice_ask("wish", "", "", 0, said, sizeof(said));
    int r = ok ? atoi(said) : SD_PLAY_UNSURE;    // (nobody knows: as if it went out, never a second one over it)
    if (r <= SD_PLAY_REFUSED) { use_log("music: known words: %s, so searched", r == SD_PLAY_REFUSED ? "the speaker can't play that again" : "not sent"); return FIND_NOT_FOUND; }
    *list = true;
    return r == SD_PLAY_PLAYS ? FIND_STARTED : FIND_UNSURE;
}
static bool may_yet(const char *said)        // what the speakers didn't manage now they may in a moment
{
    static const char *const LATER[] = { "speakers didn't answer", "didn't answer. Nothing", "finish regrouping", "speakers are busy", "can't be reached", "didn't confirm that" };
    for (size_t i = 0; i < sizeof(LATER) / sizeof(LATER[0]); i++) if (strstr(said, LATER[i])) return true;
    return false;
}
// One try. *wait: why the next one may do better, for the card; NULL: that is how it ended
static const char *voice_once(const char *room, const char *query, char *text, size_t n, unsigned asks, int k, const char **wait)
{
    char group[SF_GROUP_MAX] = "", where[FIND_ROOM_MAX] = "", as[FIND_ROOM_MAX + 1];
    int64_t end = now_ms() + ANY_MS;
    *wait = NULL;
    if (live_busy() && !sd_heap_ok()) { voice_wait(room, query, text, n); return ""; }   // too little even for the speakers
    bool asked = voice_ask_at("find", room, query, 0, text, n, group, where);
    if (!strncmp(text, "Started ", 8)) sonos_find_later_drop();   // this one instead of one that waits
    if (!strncmp(text, "Not played: the TV", 18)) return "The TV is on there";
    if (!asked || *text) {                                        // a Recent one started, or no such room
        if (!asked || (!plays(text) && may_yet(text))) *wait = "Waiting for the speakers";
        return "Speakers didn't answer";
    }
    snprintf(as, sizeof(as), "%c%s", SR_AS_GROUPED, where);
    const char *in = *room ? room : as;                           // no room said: the one picked now, as it is grouped
    bool silent = atomic_load(&s_silent);
    int64_t at = now_ms();
    int left = (int)(end - at);
    if (gone_on(asks)) { snprintf(text, n, "Something else was asked for since. Nothing changed."); return ""; }
    s_go.asks = asks;
    s_go.by = (void *)xTaskGetCurrentTaskHandle();
    s_go.moved = s_go.held = false;
    snprintf(s_go.group, sizeof(s_go.group), "%s", group);
    // the other rooms join while it searches (the worker, sd_join_step)
    bool list = false;                                            // the same words as before: what they led to, without a search
    find_t r = for_test() ? FIND_NOT_FOUND : wish_go(query, &list);
    if (!list) {
        at = now_ms();
        left = (int)(end - at);
        r = sonos_find_if(query, group, left < FIND_MS ? left : FIND_MS, go_now);
    }
    sd_join_hold(0);                                              // (in a call the rooms are clear, but not grouped yet: no group)
    if (r == FIND_STARTED || r == FIND_UNSURE) {
        if (!gone_on(asks)) atomic_store(&s_take_spent, true);   // (a newer request's words are its own)
        use_log("sonos find: the order: %s, %d ms after the search began", r == FIND_STARTED ? "taken" : "sent, no answer", (int)(atomic_load(&s_order_ms) - at));
        return voice_watch(query, s_go.group, where, r == FIND_STARTED, list, asks, atomic_load(&s_order_ms), text, n);
    }
    if (r == FIND_IN_CALL) { voice_wait(in, query, text, n); if (silent) strlcat(text, SILENT_LATER, n); return ""; }
    if (r == FIND_DROPPED) {
        snprintf(text, n, "Not played: the speakers didn't finish regrouping, so the music wasn't started.");
        *wait = s_go.moved ? "" : "Waiting for the speakers";
        return "Speakers didn't answer";
    }
    if (r == FIND_NOT_FOUND || r == FIND_DIDNT) {
        if (r == FIND_DIDNT && k < 4) *wait = "Waiting for Sonos";
        snprintf(text, n, "Not played: Sonos couldn't find or start that. Nothing changed. Ask for another name for it; a room goes in room, never in query.");
        return "Sonos couldn't find it";
    }
    bool later = r == FIND_FAILED || r == FIND_NO_MEMORY;
    if (later) *wait = r == FIND_FAILED ? "Waiting for Sonos" : "Low on memory, waiting";
    if ((!later || k) && now_ms() < end - 5000 && !gone_on(asks) && !for_test()) {   // Sonos can't be asked: what Puffs could do before
        atomic_store(&s_out_ms, 0);
        voice_ask("play", room, query, 0, text, n);
        if (!strncmp(text, "Started ", 8)) { *wait = NULL; return ""; }
        if (atomic_load(&s_out_ms)) {            // it went out: watched like any other, no second one until it's clear that nothing was loaded
            *wait = NULL;
            atomic_store(&s_order_ms, atomic_load(&s_out_ms));
            atomic_store(&s_other_order_ms, atomic_load(&s_out_ms));
            return voice_watch(query, s_go.group, where, false, true, asks, atomic_load(&s_out_ms), text, n);
        }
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
// Any music by name, the switch on. A request is never dropped for one missed answer (30 Dec): tried again for a minute, each
// time a little later, until something else is asked for. In a call it waits for the call's end instead
static const char *voice_any(const char *room, const char *query, char *text, size_t n)
{
    static const int REST_MS[] = { 1000, 2000, 4000, 7000, 10000, 12000 };
    unsigned asks = atomic_load(&s_asked), number = s_try.number;
    int64_t t0 = s_req_ms = now_ms();
    atomic_store(&s_hurry, false);
    for (int k = 0;; k++) {
        const char *wait, *why = voice_once(room, query, text, n, asks, k, &wait);
        if (!wait) return why;
        if (live_busy() && sd_known()) { voice_wait(room, query, text, n); return ""; }
        int rest = !*wait ? 0 : REST_MS[k < 6 ? k : 5];
        s_try.left = gone_on(asks);
        if (s_try.left || now_ms() + rest - t0 > KEEP_MS) {
            use_log("sonos find: %s after %d tries, %d s", s_try.left ? "left, something else was asked for" : "given up", k + 1, (int)((now_ms() - t0) / 1000));
            return why;
        }
        use_log("sonos find: try %d: %s; again in %d ms", k + 1, *wait ? wait : "a new group number", rest);
        if (*wait) atomic_store(&s_ask_why, wait);
        ask_set(number, MUSIC_ASK_RETRYING);
        for (int64_t by = now_ms() + rest; now_ms() < by && !gone_on(asks) && !live_busy() && !atomic_exchange(&s_hurry, false);) vTaskDelay(pdMS_TO_TICKS(100));
        if (gone_on(asks)) {                 // before it asks a room anything again
            s_try.left = true;
            use_log("sonos find: left, something else was asked for after %d tries, %d s", k + 1, (int)((now_ms() - t0) / 1000));
            return why;
        }
    }
}

static const char *voice_try(const char *room, const char *query, unsigned number, char *text, size_t n)   // voice_any, and the card's status
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(s_ask_room, sizeof(s_ask_room), "%s", room);
    snprintf(s_ask_query, sizeof(s_ask_query), "%s", query);
    s_ask_words = number;
    xSemaphoreGive(s_mu);
    atomic_store(&s_req_asked, atomic_load(&s_asked));
    ask_set(number, MUSIC_ASK_SEARCHING);
    s_try.number = number;
    s_try.left = false;
    atomic_store(&s_ask_why, "");
    atomic_store(&s_ask_end, 0);
    const char *why = voice_any(room, query, text, n);
    atomic_store(&s_ask_why, ma_why(text, why));
    ask_set(number, plays(text) ? (atomic_load(&s_silent) ? MUSIC_ASK_SILENT : MUSIC_ASK_PLAYING) : !strncmp(text, "Not playing yet.", 16) ? MUSIC_ASK_WAITING
            : s_try.left ? MUSIC_ASK_CANCELLED : !strcmp(why, "Can't tell if it plays") ? MUSIC_ASK_CANT_TELL : MUSIC_ASK_NOT_STARTED);
    if (!plays(text)) atomic_store(&s_ask_end, now_ms());
    if (!plays(text) && strncmp(text, "Not playing yet.", 16) && !s_try.left && *sd_first_name()) { char t[8]; voice_ask("back", "", "", 0, t, sizeof(t)); }
    if (!plays(text) && strncmp(text, "Not playing yet.", 16)) {   // it didn't start: a late yes adds nothing to what plays there
        xSemaphoreTake(s_mu, portMAX_DELAY);
        s_offer_with[0] = 0;
        xSemaphoreGive(s_mu);
    } else if (plays(text) && atomic_load(&s_offer) == OFFER_YES) {   // said while it was starting
        char said[300];
        voice_ask("include", "", "", 0, said, sizeof(said));
    }
    return why;
}

// ---- asked for in a call, now that it is over. If it doesn't play, the screen says so: nobody is listening any more
static char s_later_room[FIND_ROOM_MAX], s_later_query[FIND_QUERY_MAX], s_later_text[600];   // the task's while it runs; PSRAM (extram.lf)
static const char *_Atomic s_later_why;   // what the screen says, or NULL
static atomic_bool s_later_played, s_later_silent;   // it plays: the pill says so, and that the volume is at 0
// ---- the silent test's side (sonos_test.h): voice_try without a card, by the same way
void music_test_mark(void)
{
    s_test_drops = 0;
    s_test_asked = atomic_load(&s_asked);
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (!s_keep) s_keep = heap_caps_malloc(sizeof(*s_keep), MALLOC_CAP_SPIRAM);   // (once)
    if (s_keep) *s_keep = s_d->now;
    s_keep_plays = s_d->any_playing || !strcmp(s_d->now.state, "playing");
    xSemaphoreGive(s_mu);
}
const char *music_test_ask(const char *room, const char *said, const char *query, char *text, size_t n)
{
    const char *was = atomic_load(&s_ask_why);
    offer_new(said);
    s_try.number = 0;
    s_try.left = false;
    s_test_task = xTaskGetCurrentTaskHandle();
    atomic_store(&s_order_ms, 0);
    atomic_store(&s_test_order_ms, 0);
    atomic_store(&s_test_pressed, false);
    xSemaphoreTake(s_mu, portMAX_DELAY);
    memset(&s_mark_was, 0, sizeof(s_mark_was));
    xSemaphoreGive(s_mu);
    const char *why = voice_any(room, query, text, n);
    if (!music_test_other()) {               // (else they are the newer request's)
        atomic_store(&s_ask_why, was);
        offer_new("");
    }
    s_test_task = 0;
    return why;
}
bool music_test_other(void) { return atomic_load(&s_asked) != s_test_asked + s_test_drops; }
bool music_test_other_on(void)               // somebody's own request, and it isn't over yet
{
    music_ask_t st;
    music_ask_status(&st);
    return music_test_other() && (ma_going(st) || atomic_load(&s_later_busy) || atomic_load(&s_watching));
}
bool music_test_mine(void) { return for_test(); }
bool music_test_pressed(void) { return atomic_load(&s_test_pressed); }
bool music_test_job(void) { return ON_WORKER && atomic_load(&s_test_job); }
bool music_test_held(void) { return sonos_test_held() && music_test_job(); }
bool music_test_leaves(void)
{
    if (!s_test_task || xTaskGetCurrentTaskHandle() != s_test_task) return true;
    int64_t was = atomic_load(&s_test_order_ms);
    atomic_store(&s_test_order_ms, now_ms());
    if (sonos_test_leaves('O', "")) return true;
    atomic_store(&s_test_order_ms, was);
    s_try.no = "the silent test has stopped";
    return false;
}
void music_test_drop(void)
{
    if (!sonos_test_asks()) return;          // its request is over
    s_test_drops++;
    atomic_fetch_add(&s_asked, 1);
    atomic_store(&s_hurry, true);
}
void music_test_over(const char *room) { char t[80]; if (!music_test_other()) voice_ask("testover", room, "", 0, t, sizeof(t)); }
int64_t music_test_order(char *lead, size_t n)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(lead, n, "%s", s_mark_was.lead);
    xSemaphoreGive(s_mu);
    return atomic_load(&s_test_order_ms);
}
int64_t music_test_other_order(char *lead, size_t n)
{
    music_test_order(lead, n);
    return atomic_load(&s_other_order_ms);
}
static void later_task(void *arg)
{
    (void)arg;
    atomic_store(&s_let_go, false);
    music_ask_t st;
    bool careful = atomic_exchange(&s_careful, false);
    if (careful && !live_busy()) {
        char other[8] = "";
        if (voice_ask("other", "", "", 0, other, sizeof(other)) && *other == '1') {
            use_log("music: play: something else plays by now, so the one that failed isn't tried again");
            atomic_store(&s_ask_end, 0);
            atomic_store(&s_ask_why, "Other music plays");
            ask_set(music_ask_status(&st), MUSIC_ASK_NOT_STARTED);
            atomic_store(&s_later_busy, false);
            vTaskDeleteWithCaps(NULL);
            return;
        }
    }
    const char *why = voice_try(s_later_room, s_later_query, music_ask_status(&st), s_later_text, sizeof(s_later_text));
    bool on = !strncmp(s_later_text, "Playing ", 8) || !strncmp(s_later_text, "Started ", 8);
    bool waits = !strncmp(s_later_text, "Not playing yet.", 16);   // another call began: after that one
    if (waits && careful) atomic_store(&s_careful, true);
    use_log("sonos find: after the call, %s, stack left %u B", on ? "playing" : waits ? "waits again" : "not playing", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    if (!on && !waits && !atomic_load(&s_let_go)) atomic_store(&s_later_why, *why ? why : "That music didn't start");
    atomic_store(&s_later_silent, on && atomic_load(&s_silent));
    if (on) atomic_store(&s_later_played, true);
    atomic_store(&s_later_busy, false);
    vTaskDeleteWithCaps(NULL);
}
// ---- its card (music_ask_card.c): made once a request, kept with the talk; another start's cards are old ones
static unsigned ask_boot(void) { static unsigned b; while (!b) b = esp_random() >> 1; return b; }
static atomic_int s_ask_demo = -1;           // the screen test's
char *music_ask_card(void)
{
    static unsigned told;
    music_ask_t st;
    unsigned n = music_ask_status(&st);
    if (n == told || !n) return NULL;
    cJSON *j = NULL;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (s_ask_words == n) {
        j = cJSON_CreateObject();
        cJSON_AddNumberToObject(j, "music", 1);
        cJSON_AddNumberToObject(j, "ask", n);
        cJSON_AddNumberToObject(j, "boot", ask_boot());
        cJSON_AddStringToObject(j, "asked", s_ask_query);
    }
    xSemaphoreGive(s_mu);
    if (!j) return NULL;                     // (its words are a moment behind its number)
    told = n;
    char *t = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    return t;
}
void music_ask_demo(int state)
{
    if (atomic_load(&s_ask_demo) < 0 && (state < 0 || ma_going(atomic_load(&s_ask) & 0xFF))) return;   // never over a real one
    atomic_store(&s_ask_demo, state);
    if (state < 0) { atomic_store(&s_ask, (atomic_load(&s_ask) >> 8) << 8); return; }
    static unsigned made;                    // 0: none yet (as s_ask at the start: no card was made, 29 Dec)
    bool first = !made || made != atomic_load(&s_ask) >> 8;
    if (first) made = ask_new();
    atomic_store(&s_ask, made << 8 | (unsigned)state);
    atomic_store(&s_ask_why, "");
    if (!first) return;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(s_ask_query, sizeof(s_ask_query), "%s", "Quiet piano for a rainy day");
    s_ask_room[0] = 0;
    s_ask_words = made;
    xSemaphoreGive(s_mu);
    char *c = music_ask_card();
    if (c) nav_chat_card_preview(c);
    cJSON_free(c);
}
// "Kitchen + 2", then the shorter ways to say it (ui_status_fit): where it plays now
static void played_where(char *out, size_t n)
{
    char at[56];
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const mnow_t *w = &s_d->now;
    const char *room = *s_ask_room ? s_ask_room : w->room;
    if (*room == SR_AS_GROUPED) room += 1 + (room[1] == *SR_TAKE);   // the mark is for the worker
    music_where(at, sizeof(at), room, !strcmp(room, w->room) ? w->nmem : 0);
    if (*room) snprintf(out, n, "%s\n%.40s", at, room);
    else snprintf(out, n, "Playing");
    xSemaphoreGive(s_mu);
}
static void pill_tick(const char *why)   // the main task
{
    int64_t now = now_ms();
    if (atomic_exchange(&s_pill_tap, false)) {
        bool sent = atomic_load(&s_watching);
        if (music_later_cancel()) nav_toast("Music won't start");
        else if (sent) nav_toast("Won't try again");
        else if (atomic_load(&s_later_busy)) nav_toast("Already starting");
        else pill_off();
    }
    if (atomic_exchange(&s_later_played, false)) {
        atomic_store(&s_pill, PILL_SHOWN);
        char at[2 * 48 + 8];
        played_where(at, sizeof(at));
        bool zero = atomic_exchange(&s_later_silent, false);
        pill_say_as(zero ? "Volume is 0\nMuted" : at, !zero, NULL);
        s_pill_until = now + PILL_DONE_MS;
    } else if (why && atomic_load(&s_pill) != PILL_OFF) {   // a plain error: the toast says it whole
        atomic_store(&s_pill, PILL_SHOWN);
        pill_say(ma_short(why), NULL);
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
    static bool called;                         // a group named in a call through the Mac: copied here soon after it
    static int64_t copy_at, still_at;
    const char *still = sonos_test_still();     // the silent test couldn't unmute a room yet: said whenever Puffs is picked up, till it can
    if (still && owner_last_ms(NULL) > still_at) {
        char say[48];
        snprintf(say, sizeof(say), "Still muted: %.24s", still);
        nav_toast(say);
        still_at = now_ms() + 60000;
    }
    int64_t wish = atomic_load(&s_wish_due);     // is what was asked for still what plays?
    if (wish && now_ms() >= wish && !live_busy() && post_job(J_WISH, NULL, NULL)) atomic_store(&s_wish_due, 0);
    if (live_busy()) called = true;
    else if (called) { called = false; copy_at = now_ms() + GROUPS_AFTER_CALL_MS; }
    else if (copy_at && now_ms() >= copy_at) { copy_at = 0; post_job(J_LIMITS, NULL, NULL); }
    const char *why = atomic_exchange(&s_later_why, NULL);
    bool card = music_ask_card_up();
    if (atomic_load(&s_offer) == OFFER_OPEN && !music_include_open(OFFER_MS)) offer_over();
    pill_hide(card);
    if (atomic_exchange(&s_tap_toast, false) && !watch_now_up()) {
        char say[48];
        music_again_why(say, sizeof(say));
        nav_toast(say);
    }
    if (why && !card) nav_toast(why);        // (the card says so itself)
    static bool first_was;                   // it didn't start in the room that starts by itself, and the others play
    const bool first_late = sd_first_late();
    if (first_late && !first_was) {
        char say[48];
        snprintf(say, sizeof(say), "%.14s left out", sd_first_name());
        nav_toast(say);
    }
    first_was = first_late;
    pill_tick(why);
    music_ask_t st;
    unsigned number = music_ask_status(&st);
    if (st == MUSIC_ASK_WAITING && !live_busy() && !atomic_load(&s_later_busy) && !sonos_find_later_on()) ask_set(number, MUSIC_ASK_NOT_STARTED);   // let go: too long, or no memory
    if (atomic_load(&s_later_busy) || !sonos_find_later_due(s_later_room, s_later_query)) return;
    atomic_store(&s_later_busy, true);
    if (xTaskCreateWithCaps(later_task, "musiclater", 10240, NULL, 4, NULL, MALLOC_CAP_SPIRAM) == pdPASS) return;
    atomic_store(&s_later_busy, false);
    atomic_store(&s_later_why, "Puffs is low on memory");
}
#define FAILED_KEPT_MS (2 * 60 * 1000)      // music asked for that didn't start: Play is one more try of it this long
static unsigned ask_lately(bool *going, bool *failed)
{
    music_ask_t st;
    unsigned number = music_ask_status(&st);
    int64_t end = atomic_load(&s_ask_end);
    unsigned asked = atomic_load(&s_asked);
    bool same = asked == atomic_load(&s_req_asked);   // paused, stopped or replaced since: that one never comes back by "play"
    *going = (same && (ma_going(st) || atomic_load(&s_later_busy) || atomic_load(&s_watching))) || (atomic_load(&s_watching) && s_try.id && s_try.asked == asked);
    *failed = same && (st == MUSIC_ASK_NOT_STARTED || st == MUSIC_ASK_CANT_TELL) && end && now_ms() - end < FAILED_KEPT_MS;
    return number;
}
bool music_ask_lately(void) { bool going, failed; ask_lately(&going, &failed); return going || failed; }
music_on_t music_ask_go_on(void)
{
    bool going, failed;
    unsigned number = ask_lately(&going, &failed);
    music_on_t on = MUSIC_ON_NONE;
    if (going) { atomic_store(&s_hurry, true); on = MUSIC_ON_GOING; }
    else if (failed && ask_again(number, true)) on = MUSIC_ON_AGAIN;
    if (on) use_log("music: play, said: %s", on == MUSIC_ON_GOING ? "the music asked for is starting: that goes on" : "the music asked for didn't start: once more");
    return on;
}
bool music_play_on(const char *room, const char *said, char *text, size_t n)
{
    if (*room && (!*said || sr_heard(said, room))) return false;   // they said where. (A room GPT added by itself is none.)
    music_on_t on = music_ask_go_on();
    if (on) snprintf(text, n, "%s", on == MUSIC_ON_GOING ? "The music they asked for is starting already. Nothing changed. Say only: It's on its way."
                                    : "The music they asked for before didn't start, so that is tried once more, by itself once this call is over. Say only: I'll try it again.");
    return on != MUSIC_ON_NONE;
}
#else
void music_later_tick(void) {}
const char *music_test_ask(const char *r, const char *s, const char *q, char *t, size_t n) { (void)r; (void)s; (void)q; (void)n; t[0] = 0; return ""; }
bool music_test_other(void) { return false; }
void music_test_mark(void) {}
bool music_test_other_on(void) { return false; }
bool music_test_mine(void) { return false; }
bool music_test_pressed(void) { return false; }
bool music_test_held(void) { return false; }
bool music_test_job(void) { return false; }
bool music_test_leaves(void) { return true; }
void music_test_drop(void) {}
void music_test_over(const char *room) { (void)room; }
int64_t music_test_order(char *lead, size_t n) { (void)n; lead[0] = 0; return 0; }
int64_t music_test_other_order(char *lead, size_t n) { (void)n; lead[0] = 0; return 0; }
bool music_include_open(int within_ms) { (void)within_ms; return false; }
bool music_later_cancel(void) { return false; }
bool music_later_waiting(void) { return false; }
unsigned music_ask_status(music_ask_t *state) { *state = MUSIC_ASK_NONE; return 0; }
bool music_ask_again(unsigned number) { (void)number; return false; }
char *music_ask_card(void) { return NULL; }
const char *music_ask_why(void) { return ""; }
void music_ask_zero(char *out, size_t n) { if (n) out[0] = 0; }
void music_ask_demo(int state) { (void)state; }
bool music_ask_lately(void) { return false; }
music_on_t music_ask_go_on(void) { return MUSIC_ON_NONE; }
bool music_play_on(const char *room, const char *said, char *text, size_t n) { (void)room; (void)said; (void)text; (void)n; return false; }
void music_include(bool yes, bool own, const char *said, char *text, size_t n) { (void)yes; (void)own; (void)said; snprintf(text, n, "Nothing changed."); }
static unsigned ask_boot(void) { return 0; }
#endif
// Left out by the Mac for the request that comes next ("Den|Loft"), and their own words with a request Puffs hears itself
void music_ask_first(const char *left, const char *said)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(s_offer_mac, sizeof(s_offer_mac), "%s", left ? left : "");
    sp_device_text(s_offer_mac);             // as the rooms' own names are kept
    xSemaphoreGive(s_mu);
    offer_new(said);
}
#if CONFIG_PUFFS_LIVE_VOICE
bool music_include_open(int within_ms)       // the question waits for its answer, asked that short a time ago
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool on = atomic_load(&s_offer) == OFFER_OPEN && now_ms() - s_offer_at < within_ms;
    xSemaphoreGive(s_mu);
    return on;
}
void music_include(bool yes, bool own, const char *said, char *text, size_t n)
{
    int was = OFFER_OPEN;
    if (!music_include_open(OFFER_MS)) { offer_over(); snprintf(text, n, "No room waits for an answer now. Nothing changed."); return; }
    char list[sizeof(s_offer_rooms)], rooms[200];
    offer_rooms(list, sizeof(list));
    sr_the_rooms(list, rooms, sizeof(rooms));
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool same = *said && !strcmp(said, s_offer_said);   // the request itself, said before the question
    bool again = s_offer_again;
    xSemaphoreGive(s_mu);
    own = own || (yes ? !same && sr_lets_in(said, list) : sr_no(said));
    use_log("music: ask first: %s, %s", yes ? "yes" : "no", own ? "in their own words" : *said ? "only from the model, so it stays out" : "their words weren't heard, so it stays out");
    if (!own && (yes || *said)) {                // no clear answer: it stays out. A yes is asked for once more; a no leaves the question open
        if (yes && !again) {
            xSemaphoreTake(s_mu, portMAX_DELAY);
            s_offer_again = true;
            xSemaphoreGive(s_mu);
            snprintf(text, n, "Not added: that wasn't a clear yes in their own words. The music goes on without %.150s. Ask once more, exactly: Include %.150s too?", rooms, rooms);
            return;
        }
        if (yes) offer_over();
        snprintf(text, n, "That wasn't a clear answer, so %.150s stays out and the music goes on. Say only: OK.", rooms);
        return;
    }
    if (!atomic_compare_exchange_strong(&s_offer, &was, yes ? OFFER_YES : OFFER_NO)) { snprintf(text, n, "Nothing changed."); return; }
    if (!yes) { snprintf(text, n, "It stays out. Say only: OK."); return; }
    music_ask_t st;
    music_ask_status(&st);
    if (ma_going(st)) { snprintf(text, n, "It joins as soon as the music plays. Say only: OK."); return; }   // voice_try, then
    voice_ask("include", "", "", 0, text, n);
}
#endif
void music_voice(const char *action, const char *room, const char *query, int value, char *text, size_t n)
{
#if CONFIG_PUFFS_LIVE_VOICE
    if (!strcmp(action, "cancel")) {   // "never mind" about music that waits for the call's end (27 Dec)
        snprintf(text, n, music_later_cancel() ? "Cancelled: the music that waited for the call's end won't start. Nothing else changed."
                                               : "Nothing was waiting to start. Nothing changed.");
        return;
    }
    if (strcmp(action, "now") && strcmp(action, "volume") && strcmp(action, "louder") && strcmp(action, "quieter")) atomic_fetch_add(&s_asked, 1);
    if (!strcmp(action, "play") && *query) take_new();
    if (sonos_find_on() && !strcmp(action, "play") && *query) {
        voice_try(room, query, ask_new(), text, n);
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

static void play_answered(bool ok)          // a press of Play: the worker is through with it. Nobody took it: the button says so again
{
    if (!ok) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        snprintf(s_d->now.state, sizeof(s_d->now.state), "paused");
        s_d->fresh_now = true;
        xSemaphoreGive(s_mu);
    }
    atomic_store(&s_press_ms, 0);
}
// How a finger's Play or Pause went, for Now's button (music_now_result); known: what plays has been asked since
static atomic_int s_np_res;                 // 0 not yet, 1 taken, -1 not
static void press_done(bool play, bool ok, bool known)
{
    if (ok && (!play || !known)) {          // (a speaker may still say "playing" for a moment after it took a pause)
        xSemaphoreTake(s_mu, portMAX_DELAY);
        snprintf(s_d->now.state, sizeof(s_d->now.state), "%s", play ? "playing" : "paused");
        s_d->fresh_now = true;
        xSemaphoreGive(s_mu);
    }
    atomic_store(&s_np_res, ok ? 1 : -1);
}
static bool art_wanted(void)   // the playing song's cover is still to be asked for: right after a job's answer named it, not a rest later
{
    if (!s_open || !sync_connected() || (!app_screen_awake() && now_ms() >= s_fast_until) || now_ms() < s_art_retry) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const bool want = *s_d->now.art && strcmp(s_d->now.art, s_have_art);
    xSemaphoreGive(s_mu);
    return want;
}
static void worker(void *arg)
{
    char *buf = heap_caps_malloc(MBUF, MALLOC_CAP_SPIRAM);
    job_t j;
    int64_t next_state = 0;
    bool set_up = false;
    s_worker_task = xTaskGetCurrentTaskHandle();
    for (;;) {
        sd_bufs_idle();   // the speaker buffers (~47 KB) go once unused a while (27 Dec): taken again at the next request
        static int64_t join_at;   // rooms still to join: the next step then
        static unsigned join_for;
        static bool join_test;    // ... for the silent test
        bool got_job = xQueueReceive(s_q, &j, pdMS_TO_TICKS(join_at && join_at - now_ms() < 250 ? 20 : pwrsleep_light_on() ? 1000 : art_wanted() ? 10 : 250)) == pdTRUE;
        bool volj = got_job && j.k == J_ACT && !strcmp(j.a, "vol");
        if (got_job && j.k == J_ACT && !strcmp(j.a, "play") && !sync_connected()) play_answered(false);
        if (got_job && j.k == J_ACT && (!strcmp(j.a, "play") || !strcmp(j.a, "pause")) && !sync_connected()) press_done(false, false, false);
        if (!sync_connected()) { if (volj) s_vol_done++; continue; }   // the home Wi-Fi
        if (!set_up && storage_ready()) { sd_setup(); set_up = true; sonos_test_boot(); }   // (a silent test that was cut off: put back first)
        if (join_at && join_for != atomic_load(&s_asked)) { sd_join_stop(); join_at = 0; }   // something else was asked for
        static bool card_read;
        if (!card_read) card_read = first_from_card();
        if (!join_at) first_apply();
        if (got_job && (j.k == J_VOICE || j.k == J_PLAY || j.k == J_AGAIN || (j.k == J_ACT && !strcmp(j.a, "play")))) { join_at = 1; join_for = atomic_load(&s_asked); join_test = j.k == J_VOICE && s_voice.test; }
        atomic_store(&s_test_job, false);   // (a job of the test's says so itself, voice_job; else only its joining is: left on, a finger's volume would be refused later)
        if (!got_job && !join_at) sd_first_back();   // (nothing, unless a start was left)
        if (!got_job && join_at) {
            if (now_ms() >= join_at) {
                atomic_store(&s_test_job, join_test);
                int ms = sd_join_step();
                atomic_store(&s_test_job, false);
                join_at = ms < 0 ? 0 : now_ms() + ms;
            }
            if (join_at && join_at - now_ms() < 250) continue;   // (a longer rest: Music goes on meanwhile)
        }
        static bool limits_asked;   // once Wi-Fi is up, then each time Music opens (music_shown)
        if (!limits_asked) { limits_asked = true; post_job(J_LIMITS, NULL, NULL); }
        if (!got_job) first_gone();
        if (!got_job && !join_at) first_tell();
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
                    if (sd_any_playing() && !sonos_test_on()) { ESP_LOGI(TAG, "woke with music playing: Now playing"); s_want_open = true; }
                    break;
                }
                if ((direct = direct_state(buf))) { n = 1; break; }
                n = request("/music", HTTP_METHOD_GET, buf, MBUF, j.k == J_WAKE ? 2500 : 5000);
                if (n > 0 && parse_summary(buf) && j.k == J_WAKE && s_d->any_playing) {
                    ESP_LOGI(TAG, "woke with music playing: Now playing");
                    s_want_open = true;
                }
                break;
            case J_WISH: wish_look(); direct = true; n = 0; break;
            case J_RECENTS: {
                n = request("/music/recents", HTTP_METHOD_GET, buf, MBUF, 6000);
                bool alone = n <= 0;
                if (n > 0) { recents_keep(buf, true); recents_show(buf); s_d->rec_never = false; }
                else if (!s_rec_json && recents_from_card(buf)) {   // the Mac is off: the list from the card
                    recents_keep(buf, false);
                    recents_show(buf);
                    s_d->rec_never = false;
                    n = 1;
                } else if (!s_rec_json) { s_d->rec_never = true; s_d->fresh_rec = true; }
                if (alone && playing_now() && recents_learn() && recents_from_card(buf)) {   // started in the Sonos app, or by voice
                    recents_keep(buf, false);
                    recents_show(buf);
                    s_d->rec_never = false;
                    n = 1;
                }
                break;
            }
            case J_ACT: {
                bool play = !strcmp(j.a, "play"), press = play || !strcmp(j.a, "pause");
                int64_t t0 = now_ms();
                const char *how = "the queue as it was";
                if (play) sd_ask_again();   // a finger's: not kept from the speakers by an earlier miss
                if (sd_ready()) {
                    char rid[12];
                    if (play) { sd_join_stop(); sd_first_new(); first_quiet(); }
                    bool ok = sd_act(j.a, j.v);
                    if (play && ok) sd_first_plays(NULL);
                    // nothing loaded on the speakers (empty queue): start the newest Recent entry
                    if (!ok && sd_nothing_loaded() && newest_recent(rid, sizeof(rid)) && recent_uri_rooms(rid) && recent_quiet()) {
                        ESP_LOGI(TAG, "%s: nothing loaded, playing the newest Recent entry", j.a);
                        how = "nothing was loaded: the newest Recent";
                        sd_join_stop();
                        int first = first_form("");
                        s_tap_sent = first < 0 ? SD_PLAY_NOT_SENT : first ? play_first(sd_room()) : sd_play(s_play_uri, s_play_meta, s_play_room, s_play_group);
                        ok = s_tap_sent == SD_PLAY_PLAYS;
                        if (ok) sd_first_plays(NULL);
                        if (!ok && s_tap_sent > SD_PLAY_REFUSED) { direct = true; n = 0; refused_line("Couldn't play"); press_done(play, false, false); break; }   // sent, no answer: not the Mac's too
                    }
                    if (ok && !strcmp(j.a, "vol")) ESP_LOGD(TAG, "vol: speakers directly, done");   // a drag sends many
                    else if (ok) ESP_LOGI(TAG, "%s: speakers directly, done", j.a);
                    else music_log("%s: speakers directly: %s", j.a, sd_refused() ? "refused" : "no answer");
                    if (ok || sd_refused() || sd_skip_sent()) {   // (a next that went out is never sent by the Mac too)
                        direct = true;
                        n = direct_state(buf) ? 1 : 0;
                        if (press) use_log("music press: %s sent, %s: %s; the group is %s, %d ms", play ? "Play" : "Pause", play ? how : "to the leader", ok ? "taken" : "refused",
                                           n ? s_d->now.state : "not known", (int)(now_ms() - t0));
                        if (press) press_done(play, ok, n > 0);
                        if (!ok) refused_line(!sd_refused() && sd_skip_sent() ? "The speakers didn't answer" : !strcmp(j.a, "play") ? "Couldn't play" : "Couldn't do that");
                        break;
                    }
                }
                if (play) sd_first_back();
                ESP_LOGI(TAG, "%s: through the Mac", j.a);
                int pv = 0, from = -1;
                unsigned drag = 0;
                if (!strcmp(j.a, "vol")) {
                    sscanf(j.v, "%d %u %d", &pv, &drag, &from);
                    snprintf(path, sizeof(path), "/music/act?a=vol&v=%d&g=%u&from=%d", pv, drag, from);
                } else snprintf(path, sizeof(path), "/music/act?a=%s&v=%s", j.a, j.v);
                n = request(path, HTTP_METHOD_POST, buf, MBUF, 6000);
                if (n > 0) parse_summary(buf);
                if (press) press_done(play, n > 0, n > 0);
                if (press) use_log("music press: %s through the Mac: %s, %d ms", play ? "Play" : "Pause", n > 0 ? s_d->now.state : "no answer", (int)(now_ms() - t0));
                break;
            }
            case J_AGAIN:   // Now's playing again: nothing is sent when something plays by now
                sd_ask_again();
                if (direct_state(buf) && playing_now()) { use_log("now: play again not sent, something plays"); s_play_res = 1; n = 1; break; }
                /* fall through */
            case J_PLAY:    // a Recent plays on the speakers Music controls now (the room chip, the Control picker), not where it did before
                tap_play(j.v, j.asked, buf);
                n = 1;                       // (it says how it went itself)
                break;
            case J_ROOM:
                if ((!strcmp(j.a, "join") || !strcmp(j.a, "leave")) && sd_ready() && sd_room_in(j.v, *j.a == 'j')) { direct = true; n = direct_state(buf) ? 1 : 0; break; }
                if (!strcmp(j.a, "select") && sd_ready() && sd_select(j.v)) { direct = true; n = direct_state(buf) ? 1 : 0; break; }
                url_encode(enc, sizeof(enc), j.v);
                snprintf(path, sizeof(path), !strcmp(j.a, "everywhere") ? "/music/room?everywhere=1"
                         : !strcmp(j.a, "join") ? "/music/room?join=1&name=%s" : !strcmp(j.a, "leave") ? "/music/room?leave=1&name=%s" : "/music/room?name=%s", enc);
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
            case J_NCOV: now_cover_job(); break;
            case J_LIMITS: {   // the rooms' limits, asked of the Mac on its own (the speakers answer the state, not this)
                n = request("/music/limits", HTTP_METHOD_GET, buf, MBUF, 3000);
                cJSON *lj = n > 0 ? cJSON_Parse(buf) : NULL;
                groups_take(lj);
                ask_first_take(lj);
                if (lj) caps_take(lj);   // the Mac off or no answer: quietly keeps the NVS ones
                cJSON_Delete(lj);
                break;
            }
            }
            if (j.k == J_ROOM && (!strcmp(j.a, "join") || !strcmp(j.a, "leave"))) {
                atomic_fetch_sub(&s_room_jobs, 1);
                if (n <= 0) {
                    xSemaphoreTake(s_mu, portMAX_DELAY);
                    s_d->fresh_now = true;       // (spk_fill puts the tile back)
                    xSemaphoreGive(s_mu);
                    atomic_store(&s_room_failed, true);
                }
            }
            if (n <= 0 && j.k != J_NCOV && j.k != J_CARD && j.k != J_WAKE && j.k != J_RECENTS && j.k != J_LIMITS && j.k != J_WISH)
                music_log("%s didn't answer (job %d)", direct ? "the speakers" : "the Mac", j.k);
            if (j.k != J_CARD && j.k != J_NCOV && j.k != J_LIMITS && j.k != J_WISH) next_state = now_ms() + (now_ms() < s_fast_until ? FAST_POLL_EVERY : 3000);
            if (volj) s_vol_done++;
            if (j.k == J_ACT && !strcmp(j.a, "play")) play_answered(n > 0);
            continue;
        }
        static int64_t next_home;   // on the pal: is Sonos playing? (then home is Now playing)
        if (!s_open && s_home_idle && now_ms() >= next_home && !talk_busy() && !pwrsleep_light_on()) {
            next_home = now_ms() + 15000;
            if (!direct_state(buf) && request("/music", HTTP_METHOD_GET, buf, MBUF, 4000) > 0) parse_summary(buf);
            continue;
        }
        if (!s_open || (!app_screen_awake() && now_ms() >= s_fast_until)) continue;   // nobody looks at it: asked at once as the screen comes on (30 Dec: every 3 s all through the dark)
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
            if (!fetch_pic(want, ART_SIZE, ART_N, false)) {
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
// Four pages (11 Dec, mockup v4): Now playing, Controls, Speakers, Recent.
// Every label is one line that scrolls round when it's long: nothing wraps or overlaps.
static lv_obj_t *s_panel, *s_strip, *s_page[PAGES], *s_dots;
static int s_cur = PG_NOW;
static float s_off = -PAGE_W * PG_NOW;   // the strip's x, px

// Now playing
static lv_obj_t *s_art, *s_art_ph, *s_title, *s_sub, *s_note, *s_title_sh, *s_sub_sh;
// the volume ring on Now playing (music_logic.h), the Speakers sheet (the room chip's), the side buttons' pill
static uint8_t s_ring_fade = 255;   // the ring over the strip: whole on Now playing and Controls, gone by Speakers
static lv_obj_t *s_ring, *s_btn_pill, *s_btn_pill_l;
static int s_ring_pos = -1, s_ring_w = RING_W;   // travel 0..100 shown; the track's width
static bool s_ring_knob, s_ring_held;           // the knob shows; a finger is on the ring
static void ring_build(lv_obj_t *pg);
static void vg_show(int v, bool held);
static void vg_hide(void);
static void vg_drop(void);
static void ring_sync(void);
static sb_music_t s_bub;   // the button at the top (status_bubble.h)
static void pick_show(bool on);
static bool pick_open(void);
static lv_obj_t *s_np_prev, *s_np_play, *s_np_play_l, *s_np_next;   // the transport under the title (proposed-17)
// Controls
static lv_obj_t *s_ctl_room, *s_shuf, *s_play, *s_play_l, *s_prev, *s_next, *s_rep, *s_rep_one;
static struct { char id[16]; uint32_t key; uint16_t *px; lv_image_dsc_t dsc; } s_artpic, s_thumb[THUMB_SLOTS];
// Recent and Speakers
static lv_obj_t *s_rec_list, *s_rec_sub;
static lv_obj_t *s_rec_img[MAX_REC];
static char s_rec_img_id[MAX_REC][16];
static char s_rec_ids[MAX_REC][12];

// one line, at most w wide, scrolling round when longer (never wraps)
static lv_obj_t *one_line(lv_obj_t *l, int w)
{
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(l, w);
    return l;
}

// Text over the gradient gets the soft shadow Now playing's title has (13 Dec):
// a black copy at SHADOW_OPA, with the real label
// as its child 1 px up, so the pair lays out (flex, align) as one object. glow_label returns the
// pair (position it); glow_set / glow_line set both, in the same tick, so marquees stay in step.
static lv_obj_t *glow_label(lv_obj_t *par, const lv_font_t *f, uint32_t col, const char *t)
{
    lv_obj_t *back = label(par, f, 0x000000, t);
    lv_obj_set_style_text_opa(back, SHADOW_OPA, 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_t *front = label(back, f, col, t);
    // text_opa is inherited: without this the front took the shadow's 35% and white read grey
    // (19 Dec: "Speakers", "Tap to add or remove", "Recent" should be white)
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
static bool music_moving(void)   // a finger on it, or a page still sliding
{
    return s_finger_down || gp_spring_running(&s_off);
}
static bool page_sliding(void)   // the strip off its page: under a finger, or on its way to rest
{
    return s_off != -PAGE_W * s_cur || gp_spring_running(&s_off);
}
static bool s_bg_have;     // the gradient has the cover's colours

// The backdrop is three soft glows of the Now playing cover's own colours (220 px, not dimmed) on a
// dark base: top-left to top-right across the panel, and the bottom colour rising over it, each at
// 65% brightness so white text reads (11 Dec: the cheap gradient; mockup option B).
// LVGL's own gradients banded in RGB565 (visible blocks, 1:07), and a see-through glow over the whole
// screen cost every swiped frame a full blend (15 fps, 1:17). So it's opaque bands of small
// dithered tiles (music_band_tile), unscaled: every frame a plain copy, nothing hidden while
// moving. Since 13 Dec the bands live in the shared library ui_backdrop (the chat uses it too, 13 Dec):
// the same tiles and geometry, see ui_backdrop.h. ~138 KB in 4-7 KB pieces while
// Music is open, freed when it closes. No cover: a quiet default.
#define BACK_DEF_TL  0x2C3448   // with no cover
#define BACK_DEF_TR  0x3A2C44
#define BACK_DEF_BOT 0x1E3A44
static ui_backdrop_t s_bd;        // one set of bands,
static lv_obj_t *s_bd_box;        // seen behind the pages
#define BANDS_FLOOR (300 * 1024)   // PSRAM left free after the bands, or a flat colour instead
// A new song's colours come in over two seconds, the whole screen a step every frame (ui_backdrop_fade; 31 Dec: it was ten
// steps a second at most, each split over three frames, and stood still under a finger). It waits only while a still picture
// of Music is on the glass instead (sliding in or out, the volume screen): that can't change, and equals the page it gives
// way to.
#define FADE_MS 2000
static int s_fd_wait;                    // from then to its fade's start (-1: not known)
static void bands_free(void)   // Music closing: Pals needs the room
{
    if (s_bd_box) hide(s_bd_box, true);
    ui_backdrop_free(&s_bd);
}
static bool s_vg_on;   // (the volume screen, below)
static bool fade_covered(void) { return s_vg_on || nav_music_sliding() || (s_panel && lv_obj_get_y(s_panel) != 0); }
static void fade_done(const ui_bd_faded_t *f)
{
    char began[40] = "";
    if (s_fd_wait >= 0) snprintf(began, sizeof(began), ", began %d ms after the song", s_fd_wait);
    use_log("music colours: faded in %d ms, %d steps (%d whole), %d fps, slowest %d ms, held %d ms%s", f->ms, f->frames, f->whole,
            f->busy > 0 ? (f->frames - 1) * 1000 / f->busy : 0, f->slowest, f->held, began);
}
static void fade_to(uint32_t tl, uint32_t tr, uint32_t bot)   // from what's on the glass now
{
    const int at = atomic_exchange(&s_song_at, 0);
    if (ui_backdrop_fade(&s_bd, (const uint32_t[3]){ tl, tr, bot }, FADE_MS, fade_covered, fade_done))
        s_fd_wait = at ? (int)now_ms() - at : -1;
}
static void backdrop_tint(const uint32_t *col)   // the cover's colours (cover_cols), or NULL: a quiet default
{
    bool fresh = !ui_backdrop_ready(&s_bd);
    size_t all = ui_backdrop_bytes(PAGE_W);
    // no cover yet: slate and plum, never plain black
    uint32_t tl = col ? col[0] : BACK_DEF_TL;
    uint32_t tr = col ? col[1] : BACK_DEF_TR;
    uint32_t bot = col ? col[2] : BACK_DEF_BOT;
    // short of PSRAM: one flat colour from the cover instead of the bands (13 Dec)
    size_t free_now = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (fresh && !music_bands_fit(free_now, all, BANDS_FLOOR)) {
        uint32_t c = music_mix3(tl, tr, bot);
        ESP_LOGW(TAG, "backdrop: flat colour, PSRAM free %u KB (the bands need %u KB + %u KB spare)",
                 (unsigned)(free_now / 1024), (unsigned)(all / 1024), (unsigned)(BANDS_FLOOR / 1024));
        lv_obj_set_style_bg_color(s_panel, lv_color_hex(c), 0);
        lv_obj_set_style_bg_opa(s_panel, LV_OPA_COVER, 0);
        return;
    }
    if (!fresh && s_open && nav_music_on_top() && !nav_music_sliding()) {   // you're looking at it
        fade_to(tl, tr, bot);
        return;
    }
    atomic_store(&s_song_at, 0);
    if (!ui_backdrop_set(&s_bd, tl, tr, bot, 0)) {   // only what's missing is allocated
        ESP_LOGW(TAG, "backdrop: no room for the bands");
        bands_free();
        return;   // the panel's own black
    }
    if (fresh) ESP_LOGI(TAG, "backdrop: %d bands, %u KB; PSRAM free %u KB, largest %u KB", UI_BD_NBANDS, (unsigned)(all / 1024),
                        (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                        (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    if (s_bd_box) hide(s_bd_box, false);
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
static void chip_vol(void)   // the bubble's speaker: crossed out while the group is at 0
{
    sb_music_zero(&s_bub, s_d->now.ok && s_d->now.vol_known && s_d->now.volume <= 0);
}
// The speakers playing together: a room, "A, B", "A + 5". with: the other of two (NULL: looked up)
static void chip_room(const char *room, int nmem)
{
    const char *with = NULL;
    for (int i = 0; nmem == 2 && !with && i < s_d->now.nmem; i++) if (strcmp(s_d->now.mem[i].name, room)) with = s_d->now.mem[i].name;
    sb_music_rooms(&s_bub, room, with, nmem);
}
static void bubble_tick(void)   // what's going on, over the speakers
{
    char t[64];
    ui_bar_t what = ui_status_says(t, sizeof(t), NULL);
    // at rest and seen, it grows; else it's its size at once, as in the sliding picture
    sb_music_say(&s_bub, what, t, s_open && !music_moving() && !nav_music_sliding() && nav_music_on_top());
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
    ui_press_add_halo(b);   // the squish and a light circle: a touch you can see (13 Dec)
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    if (lbl) *lbl = l;
    return b;
}

// the transport: on Now playing and on Controls
#define PRESS_KEPT_MS 20000                 // no answer to a press by then: the button works again
static music_press_t play_pressed(bool shows)   // every Play button (LVGL task). shows: it says that music plays
{
    static int64_t last;
    static const char *const KIND[] = { "Play, what is loaded", "Pause", "the music asked for is starting: that goes on", "the music asked for didn't start: once more",
                                        "one more of the same, nothing sent" };
    int64_t now = now_ms(), sent = atomic_load(&s_press_ms);
    bool going = false, failed = false;
#if CONFIG_PUFFS_LIVE_VOICE
    unsigned number = ask_lately(&going, &failed);
#endif
    music_press_t p = music_press(shows, going, failed, sent && now - sent < PRESS_KEPT_MS, last ? now - last : MUSIC_PRESS_MORE_MS);
#if CONFIG_PUFFS_LIVE_VOICE
    if (p == MUSIC_PRESS_REQUEST) atomic_store(&s_hurry, true);
    if (p == MUSIC_PRESS_AGAIN && !ask_again(number, true)) p = MUSIC_PRESS_NOTHING;
#endif
    if (!shows) last = now;
    use_log("music press: %s", KIND[p]);
    return p;
}
static void play_send(bool pause)
{
    if (!pause) atomic_store(&s_press_ms, now_ms());
    if (!post_job(J_ACT, pause ? "pause" : "play", NULL)) atomic_store(&s_press_ms, 0);   // what the button said, never "the other one"
}
static void play_cb(lv_event_t *e)
{
    if (s_swiped) return;
    (void)e;
    bool playing = !strncmp(s_d->now.state, "playing", sizeof(s_d->now.state));   // bounded: a clean regen builds (18 Dec)
    music_press_t p = play_pressed(playing);
    if (p > MUSIC_PRESS_PAUSE) return;       // the button keeps what the speakers said
    snprintf(s_d->now.state, sizeof(s_d->now.state), "%s", playing ? "paused" : "playing");   // at once; the speakers confirm
    s_d->fresh_now = true;
    play_send(playing);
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

// Left by hand (a pull down, 20 Dec: the Home page went, the pull down is the way home): the pal is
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
    sb_music_build(&s_bub, pg);   // above the cover: what's going on and the speakers; a tap opens the Speakers sheet
    pressable(s_bub.box, chip_cb, NULL);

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

    // title and artist · album with a faint soft shadow (11 Dec; kept, 13 Dec): a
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
    // artist line full white (19 Dec: all of Music's text white; was 72%)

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
    chip_vol();
    bubble_tick();
    const char *title = *n->title ? n->title : (*n->container ? n->container : "Not playing");
    char sub[140];
    if (*n->artist && *n->container) snprintf(sub, sizeof(sub), "%s · %s", n->artist, n->container);
    else snprintf(sub, sizeof(sub), "%s", *n->artist ? n->artist : n->container);
    bool playing = !strcmp(n->state, "playing");
    if (s_pend.on) {   // a Recent you just tapped: its name and "Starting…" till the speakers answer
        hide(s_note, true);
        hide(s_title, false); hide(s_sub, false); hide(s_title_sh, false); hide(s_sub_sh, false);
        title = s_pend.title;
        snprintf(sub, sizeof(sub), s_pend.ask ? "Finding your music" : "Starting…");
        playing = true;
    }
    set_text(s_title_sh, title);
    set_text(s_title, title);
    set_text(s_sub_sh, sub);
    set_text(s_sub, sub);
    set_text(s_np_play_l, playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    if (s_pend.on && s_pend.ask && !s_pend.ring) s_pend.ring = music_ask_ring(s_np_play, NP_PLAY_D, 4, 0x000000, 0xD1D1D6);
    else if (!(s_pend.on && s_pend.ask) && s_pend.ring) { lv_obj_delete(s_pend.ring); s_pend.ring = NULL; }
    ring_sync();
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

// a volume to the bridge: "" = the group (keeps each speaker's share), else one speaker
// from: the volume the gesture began at (never more than VOL_RISE_MAX over it), or -1: the side buttons' own steps
static int s_btn_before = -1;               // the volume a press of the side buttons began at
static void send_volume(const char *room, int v, int from, unsigned drag)
{
    v = music_vol_guard(v, from);
    v = *room ? sp_vol_clamp(v, sp_room_cap(room)) : sp_vol_clamp(v, s_vol_cap);   // the limit; sonos_direct and the bridge clamp again
    char b[40];
    if (*room) snprintf(b, sizeof(b), "%d", v);
    else snprintf(b, sizeof(b), "%d %u %d", v, drag, from >= 0 ? from : s_btn_before);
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
#define RING_SPECK     8     // at volume 0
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

// All the way down (0): one small white speck where the ring begins, on the thin ring and the thick one alike, and no knob
// (29 Dec)
static void ring_speck(lv_layer_t *layer, const lv_area_t *c)
{
    if (s_ring_pos) return;
    int x, y;
    music_ring_point(0, &x, &y);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_white();
    r.bg_opa = s_ring_fade;
    r.radius = LV_RADIUS_CIRCLE;
    lv_area_t a = { c->x1 + x - RING_SPECK / 2, c->y1 + y - RING_SPECK / 2, c->x1 + x + RING_SPECK / 2 - 1, c->y1 + y + RING_SPECK / 2 - 1 };
    lv_draw_rect(layer, &r, &a);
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
    ring_speck(layer, &c);   // (under the track: white under white stays white)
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
    if (s_ring_knob && s_ring_pos > 0) {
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
#define VG_ZERO_MS   4000       // up by itself as music starts at 0
#define VG_NAME_GAP  12         // the name's top this far under the number's box
#define VG_NAME_OPA  153        // 60% white
#define VG_K_FULL    32         // the picture as it is (no dim): 32/32 kept
#define VG_K_DIM     ((100 - VG_DIM) * 32 + 50) / 100   // 9/32 kept: VG_DIM % black
static lv_obj_t *s_vg, *s_vg_num, *s_vg_name, *s_vg_hint;
static bool s_zero_on;           // up by itself, the volume still 0: a tap or a swipe only closes it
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
    hide(s_vg_hint, true);
    s_zero_on = false;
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
    if (s_zero_on) lv_obj_set_style_text_opa(s_vg_hint, (lv_opa_t)(t * 255 / 256), 0);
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
    at(s_vg_hint, 233, cy + sz.y / 2 + VG_NAME_GAP + 12 + 36);
}
static void vg_show(int v, bool held)   // the ring held (the knob) or the side buttons (none): it never sends a volume
{
    (void)held;   // the knob is the ring's own (ring_width): the screen is the same
    if (!s_vg || !s_panel) return;
    if (v > 0 && s_zero_on) { s_zero_on = false; hide(s_vg_hint, true); }   // turned up: the volume screen as ever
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
    s_vg_hint = label(p, &inter_semibold_20, 0xFFFFFF, "Slide the ring to turn it up");
    vg_place("0%");
    hide(s_vg_hint, true);
    hide(s_vg_num, true);
    hide(s_vg_name, true);
}

static void ring_hold(bool on, int v)   // a finger on the ring: thick, the knob, the volume screen over Music
{
    if (!on) chip_vol();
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
static int64_t s_btn_sent;
static bool s_btn_pending;
static lv_timer_t *s_btn_timer;
static void btn_settle(lv_timer_t *t)
{
    lv_timer_pause(t);
    if (!s_ring_held) {
        ring_width(RING_W, false);
        chip_vol();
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
    if (pick_open()) speaker_tiles_group(v, VOL_CAP);
    lv_timer_set_period(s_btn_timer, VG_BTN_MS);
    lv_timer_reset(s_btn_timer);
    lv_timer_resume(s_btn_timer);
}
// Music started and the group is at 0: the volume screen by itself for VG_ZERO_MS (29 Dec, from the
// mockup). The ring or a side button turns it up from here, a tap or a swipe closes it. It never sends a volume.
static music_zero_t s_zero;
static void zero_show(void)
{
    s_zero_on = true;
    ring_width(RING_W_HELD, true);
    vg_show(0, false);
    hide(s_vg_hint, false);
    lv_timer_set_period(s_btn_timer, VG_ZERO_MS);
    lv_timer_reset(s_btn_timer);
    lv_timer_resume(s_btn_timer);
    use_log("volume screen: music started at 0, shown");
}
static void zero_check(void)   // music_tick, display lock held
{
    const bool can = s_open && nav_music_on_top() && s_cur == PG_NOW && !pick_open() && !s_ring_held && !s_vol_held &&
                     !s_vg_on && !s_pend.on && s_ring_pos >= 0 && s_d->now.vol_known &&
                     app_screen_awake() && !cam_quiet_now() && !cam_alert_showing() && !talk_busy() && !live_busy();   // never over a talk or an alert, nor on a resting screen
    if (s_d->now.ok && music_zero_due(&s_zero, !strcmp(s_d->now.state, "playing"), s_d->now.volume, now_ms(), can)) zero_show();
}
static void btn_cb(void *arg)   // LVGL task, display lock held
{
    (void)arg;
    int steps = atomic_exchange(&s_btn_steps, 0), end = atomic_exchange(&s_btn_end, 0);
    if (!s_d || !s_panel || !s_btn_pill) return;
    int v = s_d->now.volume;
    if (steps) {
        if (s_btn_before < 0) { s_btn_before = v; s_vol_drag++; }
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
            send_volume("", v, -1, s_vol_drag);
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
            send_volume("", v, -1, s_vol_drag);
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
    // the shared rubber band past the ends while it scrolls (17 Dec). Not ui_page_follow's
    // stretch: a list resting at an end hands up/down to the chat or the drawer (11 Dec),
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
    lv_obj_t *s = glow_line(glow_label(l, &inter_semibold_17, 0xFFFFFF, subtitle), 300, LV_TEXT_ALIGN_CENTER);   // white, semibold (13 Dec; 16 Dec: thin read grey)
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
    // shown at once, in this tick (19 Dec): its name,
    // "Starting…" and its cover, until the speakers say it's playing, or not (music_tick)
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_pend.on = i < s_d->nrec;
    s_pend.ask = 0;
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

// what the cards show, but for how long ago: the list that comes in with each opening is nearly always the one they show
static uint32_t rec_key(void)
{
    uint32_t h = s_d->nrec ? (uint32_t)s_d->nrec : 100 + s_d->rec_never;
    for (int i = 0; i < s_d->nrec; i++) {
        const mrec_t *m = &s_d->rec[i];
        const char *w[] = { m->id, m->title, m->kind, m->art, m->playing ? m->room : "" };
        for (int k = 0; k < 5; k++) h = h * 16777619u ^ music_pic_key(w[k]);
        h = h * 16777619u ^ m->playing;
    }
    return h;
}
static void rec_card(int i)
{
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
    lv_obj_set_style_text_color(ui_card_sub_label(c), lv_color_hex(0xFFFFFF), 0);   // white, not the library's grey (16 Dec: hard to see)
    if (m->playing) equalizer(c);
}
// One card a call: the 16 took ~190 ms in one go (31 Dec), and they are made again at each opening, a closed Music keeps none.
// True: all there. The same list's cards stay
static EXT_RAM_BSS_ATTR uint32_t s_rec_key;    // the list the cards are of
static EXT_RAM_BSS_ATTR bool s_rec_half;       // ... and not all of them are there yet
static bool rec_may(void)     // not while you're scrolled into it, but for the rest of the same list, which comes in under it
{
    if (s_cur != PG_RECENT || lv_obj_get_scroll_y(s_rec_list) <= 0) return true;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const uint32_t key = rec_key();
    xSemaphoreGive(s_mu);
    return s_rec_half && key == s_rec_key;
}
static bool rec_fill(void)
{
    static EXT_RAM_BSS_ATTR int took, most;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const uint32_t key = rec_key();
    xSemaphoreGive(s_mu);
    const int there = (int)lv_obj_get_child_count(s_rec_list) - 2;   // (its title and subtitle)
    if (key == s_rec_key && !s_rec_half && there == LV_MAX(s_d->nrec, 1)) {
        for (int i = 0; i < s_d->nrec; i++) {
            const mrec_t *m = &s_d->rec[i];
            lv_obj_t *c = lv_obj_get_child(s_rec_list, 2 + i);
            char line[96];
            if (m->playing) continue;
            music_rec_line(line, sizeof(line), m->kind, "", m->ago);
            if (strcmp(lv_label_get_text(ui_card_sub_label(c)), line)) ui_card_set_sub(c, line);
        }
        return true;
    }
    const int64_t t0 = esp_timer_get_time();
    // cards after the title (and its empty subtitle). Each entry plays on the room Music controls now
    // (the chip), so its grey line names no room: its kind and when, only
    if (key != s_rec_key || !s_rec_half) {   // another list: from its first card
        while (lv_obj_get_child_count(s_rec_list) > 2) lv_obj_delete(lv_obj_get_child(s_rec_list, 2));
        hide(s_rec_sub, true);
        for (int i = 0; i < MAX_REC; i++) { s_rec_img[i] = NULL; s_rec_img_id[i][0] = 0; }
        s_rec_key = key;
        s_rec_half = true;
        took = most = 0;
    }
    if (!s_d->nrec) {
        lv_obj_t *l = one_line(label(s_rec_list, &inter_semibold_17, 0xFFFFFF, s_d->rec_never
                               ? "Needs your Mac to list what you played." : "Play something on Sonos and it shows up here."), 320);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        s_rec_half = false;
        return true;
    }
    // the card library (13 Dec): the cover in the lead slot, the title, a grey line like
    // "Playlist · Office + 5 · 57 min" ("Playing · Office + 5" for the one playing, first, with
    // the white equalizer on the right)
    const int i = (int)lv_obj_get_child_count(s_rec_list) - 2;
    if (i < s_d->nrec) rec_card(i);
    const int ms = (int)((esp_timer_get_time() - t0) / 1000);
    took += ms;
    if (ms > most) most = ms;
    if (i + 1 < s_d->nrec) return false;
    s_rec_half = false;
    use_log("recent: %d cards made in %d ms, %d ms at most at once", s_d->nrec, took, most);
    return true;
}

static int room_index(const char *name)
{
    for (int i = 0; i < s_d->nr; i++) if (!strcmp(s_d->rooms[i].name, name)) return i;
    return -1;
}
// ---- the Speakers sheet (30 Dec: before: a row a room with a circle, 27 Dec): speaker_tiles.c shows
// them and tells a tap from a hold; here is what they are and what each asks of the speakers
static struct { char room[40]; bool in; } s_tapped;   // the last tap's room, and what it was before
static bool spk_join(const char *name, bool in)   // the "join" or "leave" job. Is it in the music now?
{
    int i = room_index(name), on = 0;
    if (i < 0) return !in;
    for (int k = 0; k < s_d->nr; k++) on += s_d->rooms[k].selected;
    mroom_t *m = &s_d->rooms[i];
    snprintf(s_tapped.room, sizeof(s_tapped.room), "%s", m->name);
    s_tapped.in = m->selected;
    // the tile changes at once (the speakers confirm); the last one stays: it pauses instead
    if (!music_untick_allowed(m->selected, on)) snprintf(s_d->now.state, sizeof(s_d->now.state), "paused");
    else {
        m->selected = !m->selected;
        s_d->now.nmem = on + (m->selected ? 1 : -1);   // the chip's "+ N" at once, too
    }
    s_d->fresh_now = true;
    use_log("speakers: a room %s", m->selected ? "in" : "out");
    post_room(m->name, in);   // the wish itself, so that sent twice it is the same
    return m->selected;
}
static void spk_take(const char *room)   // the "select" job: that room's group is the one Puffs controls (nothing regroups)
{
    int i = room_index(room);
    if (i < 0) return;
    char name[40];
    snprintf(name, sizeof(name), "%s", *s_d->rooms[i].with ? s_d->rooms[i].with : s_d->rooms[i].name);
    int n = 0;
    for (int k = 0; k < s_d->nr; k++) {
        mroom_t *m = &s_d->rooms[k];
        m->selected = !strcmp(m->name, name) || !strcmp(m->with, name);
        n += m->selected;
    }
    use_log("speakers: another group (%d rooms)", n);
    post_job(J_ROOM, "select", name);
    chip_room(name, n);   // at once; the speakers' answer fills in the rest
}
// A finger on the bar (room "": the group, in proportion) or on a room's own tile. Sent while it slides, one group order at a
// time, and always the last one
static void spk_vol(const char *room, int v, int from, bool last)
{
    static int sent, n;
    static int64_t at;
    if (!s_vol_held) { s_vol_held = true; s_vol_drag++; sent = from; n = 0; at = 0; }
    mnow_t *w = &s_d->now;
    if (!*room) w->volume = v;
    else {
        int sum = 0, known = 0;
        for (int i = 0; i < w->nmem && i < MAX_MEMBERS; i++) {
            if (!strcmp(w->mem[i].name, room)) w->mem[i].volume = v;
            if (w->mem[i].volume >= 0) { sum += w->mem[i].volume; known++; }
        }
        if (known && known == w->nmem) w->volume = (sum + known / 2) / known;   // the group's is their average
    }
    const bool free_now = *room || !vol_in_flight();
    if (!last) {
        if (v == sent || !free_now || now_ms() - at < RING_SEND_MS) return;
        at = now_ms();
        n++;
        sent = v;
        send_volume(room, v, from, s_vol_drag);
        return;
    }
    if (n || v != from) {                                     // never just for a touch
        if (free_now) send_volume(room, v, from, s_vol_drag);
        else { s_vol_final = v; s_vol_from = from; s_vol_final_drag = s_vol_drag; }   // music_tick sends it after the one on its way
    }
    s_vol_held = false;
    ring_sync();
}
static const st_ask_t SPK_ASK = { spk_join, spk_take, spk_vol };
static int spk_rooms(st_room_t *out, bool sorted)   // as they are now
{
    const mnow_t *w = &s_d->now;
    st_state_t s[MAX_ROOMS];
    int ord[MAX_ROOMS], n = s_d->nr;
    for (int i = 0; i < n; i++) { s[i] = st_state_of(s_d->rooms[i].selected, s_d->rooms[i].playing, s_d->rooms[i].tv); ord[i] = i; }
    if (sorted) st_order(s, n, ord);
    for (int k = 0; k < n; k++) {
        const mroom_t *m = &s_d->rooms[ord[k]];
        const int cap = sp_room_cap(m->name);
        out[k] = (st_room_t){ .state = s[ord[k]], .tv = m->tv, .vol = -1, .cap = cap };
        snprintf(out[k].name, sizeof(out[k].name), "%s", m->name);
        for (int i = 0; i < w->nmem && i < MAX_MEMBERS; i++) if (!strcmp(w->mem[i].name, m->name)) out[k].vol = w->mem[i].volume;
        if (out[k].vol < 0 && w->nmem <= 1 && w->vol_known && m->selected) out[k].vol = w->volume;   // alone: the group's is its own
        out[k].guess = out[k].vol < 0;
        if (out[k].guess) out[k].vol = LV_MIN(w->volume, cap);   // it joins at the group's volume
        music_tile_line(m->tv, m->with, m->line, out[k].line, sizeof(out[k].line));
    }
    return n;
}
static void spk_fill(void)   // while it's open: each tile in place, never in another order
{
    if (atomic_load(&s_room_jobs)) return;   // a tap on its way: what came is older than it
    if (atomic_exchange(&s_room_failed, false)) {
        int i = room_index(s_tapped.room);
        if (i >= 0 && s_d->rooms[i].selected != s_tapped.in) {   // nobody answered: as it was
            s_d->rooms[i].selected = s_tapped.in;
            s_d->now.nmem += s_tapped.in ? 1 : -1;
        }
        nav_toast("Speakers didn't answer");
        use_log("speakers: the tap came to nothing");
    }
    if (!pick_open() || s_vol_held) return;
    static EXT_RAM_BSS_ATTR st_room_t r[MAX_ROOMS];
    speaker_tiles_group(s_d->now.vol_known ? s_d->now.volume : -1, VOL_CAP);
    speaker_tiles_set(r, spk_rooms(r, false));
}
static bool pick_open(void) { return speaker_tiles_up(); }
static void pick_show(bool on)
{
    if (!s_panel) return;
    if (!on) { speaker_tiles_close(false); return; }
    if (pick_open()) return;
    static EXT_RAM_BSS_ATTR st_room_t r[MAX_ROOMS];
    const int n = spk_rooms(r, true);
    const uint32_t *c = ui_backdrop_to(&s_bd);   // the song's colours, as behind Music
    const uint32_t none[3] = { BACK_DEF_TL, BACK_DEF_TR, BACK_DEF_BOT };
    speaker_tiles_group(s_d->now.vol_known ? s_d->now.volume : -1, VOL_CAP);
    speaker_tiles_open(s_panel, ui_backdrop_ready(&s_bd) ? c : none, r, n, &SPK_ASK);
    post_job(J_STATE, NULL, NULL);   // each room's own volume, now
}

// ------------------------------------------------- the finger: pages sideways, sheets up/down
// Like the chat sheet and the drawer (nav.c): the strip follows the finger 1:1,
// a little rubber band past the ends, and on release the flick is projected
// (ui_drag) and a spring with the finger's speed settles on the nearest page
// (at most one page per swipe): past halfway, or a quick flick, turns the page.
// Up and down go to nav: the drawer comes up over Music, the chat comes down.
// Polled (like watch.c), so buttons and lists underneath keep their own touches.
enum { D_NONE, D_WAIT, D_PAGE, D_SHEET, D_IGNORE, D_RING };
static lv_timer_t *s_drag_timer;

static bool hit(lv_obj_t *o, lv_point_t p, int pad)
{
    if (!o || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return false;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    return p.x >= a.x1 - pad && p.x <= a.x2 + pad && p.y >= a.y1 - pad && p.y <= a.y2 + pad;
}

// Music took a drag (page, sheet, the ring): LVGL may already have moved a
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
    list_one_settle(s_rec_list);
}

// a press in the ring's band that's on none of the buttons inside it (they keep their taps): the ring's
static bool ring_band(lv_point_t p)   // the bubble over its top counts too: a turn begun there is the volume, a tap or a hold stays its own
{
    if (!music_ring_at_end(p.x, p.y, s_ring_pos) && !music_ring_hit(p.x, p.y)) return false;
    lv_obj_t *own[] = { s_ctl_room, s_np_prev, s_np_play, s_np_next, s_prev, s_play, s_next, s_shuf, s_rep };
    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++)
        if (hit(own[i], p, 6)) return false;
    return true;
}

static void drag_tick(lv_timer_t *t)
{
    (void)t;
    static int mode = D_NONE, start_page;
    static bool rg;                             // the press began on the volume ring
    static bool rg_own;                         // ...on the bubble, or inside the band by the level's end: only a turn counts, a tap isn't the ring's
    static bool rg_end;                         // ...by the level's visible end
    static bool r_first;                        // held in the ring's upper part: which way it goes first is still open
    static int rg_moved_ms = -1;                // it began there but moved before the hold: when (the near-miss log)
    static int rg_off, rg_r;                    // and how far off the ring's tangent it went, from how far out
    static int r_prev;                          // the held ring: the finger's last sweep
    static bool r_left;                         // ...it came well inside the ring: the volume stays till it lifts
    static int n_sent;                          // how often this turn sent (its log line)
    static EXT_RAM_BSS_ATTR vol_drag_t vd;      // the volume under the finger, as in the Speakers sheet (music_logic.h)
    static int64_t t_down;                      // when the finger went down (the hold's clock)
    static int v_now, v_begin, v_sent;   // v_begin: the volume when the finger took it; v_sent: the last sent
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
    if (pressed && mode == D_NONE && pick_open()) { mode = D_IGNORE; return; }   // the Speakers sheet: its own scroll, pull and tiles (speaker_tiles.c)
    if (pressed && mode == D_NONE) {
        mode = D_WAIT;
        rg_moved_ms = -1;
        rg = (s_cur == PG_NOW || s_cur == PG_CTRL) && !gp_spring_running(&s_off) && ring_band(p);
        rg_own = rg && (sb_music_has(&s_bub, p.x, p.y) || !music_ring_hit(p.x, p.y));
        rg_end = rg && music_ring_at_end(p.x, p.y, s_ring_pos);
        t_down = esp_timer_get_time();
        s_swiped = s_zero_on;   // the volume screen up by itself: the buttons under it take no tap
        p0 = p;
        off0 = s_off;
        start_page = s_cur;
        ui_drag_begin(&gx, p.x);
        ui_drag_begin(&gy, p.y);
        return;   // the direction decides, once it has moved
    }
    if (pressed) {
        ui_drag_move(&gx, p.x);
        ui_drag_move(&gy, p.y);
        int dx = p.x - p0.x, dy = p.y - p0.y;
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
            r_left = r_left || music_ring_left(p.x, p.y);   // through the middle the angle swings round: not followed
            if (r_left) return;
            if (r_first) {                      // held, then straight down: nothing, never the volume
                int g = music_ring_gesture(p0.x, p0.y, dx, dy, 0, true);
                r_left = g == MG_IGNORE;
                if (g != MG_TURN) return;
                r_first = false;                // counted from where it was held; louder comes at its own pace
            }
            int v = v_now = music_vdrag_move(&vd, music_ring_dsweep(r_prev, now) * 100.0f / RING_SPAN, now_ms());
            r_prev = now;
            int pos = music_vol_to_pos_cap(v, VOL_CAP);
            ring_set(pos);
            ring_hold(true, v);
            ui_detent_move(&s_vdet, v, 0, 100);
            s_d->now.volume = v;
            // live, a few times a second, one command at a time; the last one always goes on release
            if (v != v_sent && !vol_in_flight() && now_ms() - sent_at > RING_SEND_MS) {
                sent_at = now_ms();
                v_sent = v;
                n_sent++;
                send_volume("", v, v_begin, s_vol_drag);
            }
            return;
        }
        if (mode == D_WAIT && rg) {
            // on the ring: a still hold, or a turn along it from the band's outer part (27 Dec), is the volume;
            // toward / away from the centre or at a slant is what it is anywhere else (music_ring_gesture)
            int ms = (int)((esp_timer_get_time() - t_down) / 1000);
            int g = music_ring_gesture(p0.x, p0.y, dx, dy, rg_own ? 0 : ms, rg_end);
            if (g == MG_WAIT) return;
            if ((g == MG_RING || g == MG_TURN) && !s_d->now.vol_known) { mode = D_IGNORE; return; }   // not told the volume yet: nothing to turn from
            if (g == MG_RING || g == MG_TURN) {
                mode = D_RING;
                s_vol_drag++;
                s_vol_held = true;
                v_now = v_begin = v_sent = s_d->now.volume;   // the CURRENT volume: nothing jumps to the finger
                if (g == MG_RING) use_log("ring hold: from %d", v_begin);   // once a hold, never a frame (26 Dec)
                else use_log("ring turn: from %d, %d deg off the ring, r %d, %d ms", v_begin,
                             music_ring_off_tangent(p0.x, p0.y, dx, dy),
                             (int)lround(hypot(p0.x - RING_CX, p0.y - RING_CY)), ms);
                r_prev = music_ring_sweep(p.x, p.y);   // a turn counts from here: the 14 px that decided it move nothing
                r_left = false;
                r_first = g == MG_RING && p0.y < RING_PULL_Y;
                n_sent = 0;
                music_vdrag_begin(&vd, v_begin, VOL_CAP, now_ms());
                vd.gentle = p0.y < MUSIC_TOP_BAND;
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
            int g = music_swipe_way(dx, dy);
            if (g == MG_WAIT) return;   // still a tap
            if (s_zero_on) {   // up by itself: any swipe takes it away, and only that
                vg_drop();
                ring_width(RING_W, false);
                mode = D_IGNORE;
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
                // at the screen's edge toward its sheet (11 Dec: top edge down =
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
        } else if (mode == D_SHEET) {
            nav_music_sheet(1, dy, 0);
        }
        return;
    }
    // released
    if (mode == D_WAIT) {   // a tap: never a volume
        // a ring press that moved past the slop but chose no way yet (under RING_TURN_PX) is no tap (27 Dec)
        if ((p.x - p0.x) * (p.x - p0.x) + (p.y - p0.y) * (p.y - p0.y) > RING_HOLD_SLOP * RING_HOLD_SLOP || rg_own) rg = false;
        if (s_zero_on) { ring_width(RING_W, false); vg_hide(); }        // up by itself: a tap closes it
        else if (rg && s_d->now.nmem > 1) pick_show(true);                     // the ring, grouped: each speaker's own volume
    } else if (mode == D_RING) {
        if (n_sent || v_now != v_begin) { s_vol_final = v_now; s_vol_from = v_begin; s_vol_final_drag = s_vol_drag; }   // never just for a touch; music_tick sends it once nothing is in flight
        use_log("ring hold: %d -> %d, %s (%d on the way), from %d,%d, %d speakers%s", v_begin, v_now, n_sent || v_now != v_begin ? "sent" : "no change",
                n_sent, (int)p0.x, (int)p0.y, s_d->now.nmem > 1 ? s_d->now.nmem : 1, r_left ? ", left the ring" : "");
        ui_detent_end();
        ring_hold(false, v_now);
        s_vol_held = false;
    } else if (mode == D_PAGE) {
        float v = ui_drag_velocity(&gx);
        go_page(ui_carousel_target(s_off, v, start_page, PAGES, PAGE_W), v);   // the shared carousel's choice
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
static void art_show(uint16_t *px, uint32_t key, const char *id, const uint32_t *col)   // col: its colours; NULL: a stand-in's, read here
{
    uint32_t own[3];
    if (!col) { cover_cols(px, ART_N, own); col = own; }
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
    backdrop_tint(col);   // its colours: the gradient behind every page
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
        art_show(px, 0, "", NULL);
        return;
    }
}

// Now playing while music asked for by voice is still being found: the request, "Finding your music", a grey cover with the
// wordmark, a ring on the play button. The song fills in in place (music_tick)
extern const lv_image_dsc_t sonos_word;
static void ask_cover(void)
{
    uint16_t *px = heap_caps_malloc(ART_N * ART_N * 2, MALLOC_CAP_SPIRAM);
    if (!px) return;
    for (int i = 0; i < ART_N * ART_N; i++) px[i] = lv_color_to_u16(lv_color_hex(0x3A3A3C));
    int w = sonos_word.header.w, h = sonos_word.header.h, x0 = (ART_N - w) / 2, y0 = (ART_N - h) / 2;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
        px[(y0 + y) * ART_N + x0 + x] = lv_color_to_u16(lv_color_mix(lv_color_white(), lv_color_hex(0x3A3A3C), sonos_word.data[y * w + x]));
    art_show(px, 0, "", NULL);
}
static bool s_hang_due;   // the tap ended a talk: its hang-up (the link's close, a chime, the search) waits for the slide
void music_slid(void)
{
    if (!s_hang_due) return;
    s_hang_due = false;
    if (live_busy() && !live_hung()) live_stop_by("Go to music");
}
void music_ask_open(unsigned number, const char *asked)
{
    if (number && live_busy() && !live_hung()) {   // the talk ends, then the request starts: silent at once, the rest after the slide
        s_hang_due = true;
        live_hush();
    }
    if (number) {   // before it opens: its first picture is the request's (music_shown)
        s_pend.on = true;
        s_pend.ask = number;
        snprintf(s_pend.title, sizeof(s_pend.title), "%s", asked);
        s_pend.t0 = now_ms();
    }
    nav_open_music_locked();
    if (!s_open && number) s_pend.on = false;
    if (!nav_music_sliding()) music_slid();   // up already, or it couldn't open
}
void music_ask_song(char *song, size_t sn, char *room, size_t rn, int *more)
{
    const mnow_t *w = &s_d->now;
    bool on = s_d && w->ok && !strcmp(w->state, "playing");
    snprintf(song, sn, "%s", on ? w->title : "");
    snprintf(room, rn, "%s", on ? w->room : "");
    *more = on && w->nmem > 1 ? w->nmem - 1 : 0;
}

static void song_pic(mpic_t p)
{
    art_show(p.px, p.key, p.id, p.col);
    if (s_open_us && p.key) {
        use_log("music cover: %d ms from open, source %s", (int)((esp_timer_get_time() - s_open_us) / 1000),
                p.src == PIC_KEPT ? "kept" : p.src == PIC_CARD ? "card" : "bridge");
        s_open_us = 0;
    }
}
// Under a finger only the playing song's cover comes in, with its colours: a picture handed over and a fade begun (31 Dec:
// it waited for the finger to lift, from when each new cover's gradient was drawn whole at once), but never while the pages
// slide. Display lock held.
static void take_song_pic(void)
{
    for (int i = 0; i < INBOX; i++) {
        mpic_t p = { 0 };
        xSemaphoreTake(s_mu, portMAX_DELAY);
        if (s_inbox[i].px && s_inbox[i].n == ART_N && !s_inbox[i].card) {
            p = s_inbox[i];
            s_inbox[i].px = NULL;
        }
        xSemaphoreGive(s_mu);
        if (p.px) song_pic(p);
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
        if (p.n == ART_N) song_pic(p);
        else {   // a Recent cover: into a free slot, else one whose card is off screen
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
static void swipe_frames(lv_event_t *e)
{
    (void)e;
    static int64_t last, sum, worst;
    static int n, slow;
    int64_t t = esp_timer_get_time();
    {   // the tear meter's movements (27 Dec): a page swipe
        static bool page_was;
        ui_meas_track(&page_was, s_open && !s_vg_on && music_moving() && !speaker_tiles_up(), "music page");
    }
    if (s_vg_on && s_vg_dir == 0) vg_frame(t);   // the volume screen up: its slide frames
    if (s_open && music_moving() && !s_vg_on && !speaker_tiles_up()) {   // a page swipe (a ring hold is timed by the volume screen's line)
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
    static EXT_RAM_BSS_ATTR bool hooked;   // (built at each opening, 31 Dec: closed, it gives all of it back, music_freed)
    if (!hooked) lv_display_add_event_cb(lv_display_get_default(), swipe_frames, LV_EVENT_REFR_READY, NULL);
    hooked = true;
    const int64_t t0 = esp_timer_get_time();
    s_panel = panel;
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x000000), 0);
    // the cover's colours as a gradient behind every page: it stays put while the pages slide over
    // it (11 Dec)
    s_bd_box = ui_backdrop_create(&s_bd, panel, PAGE_W);
    // a fade's slabs, cut between Now playing's things; busy: the button at the top, the title, the artist, the transport
    static const int16_t CUT[] = { 0, 40, 80, 240, 272, 304, 376 };
    ui_backdrop_slabs(&s_bd, CUT, sizeof(CUT) / sizeof(CUT[0]), 1 << 1 | 1 << 3 | 1 << 4 | 1 << 5);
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
    btn_build(panel);    // the side buttons' pill, over everything
    s_cur = PG_NOW;
    strip_apply(NULL, -PAGE_W * PG_NOW);
    dots_show();
    now_fill();
    ctrl_fill();
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (s_d->nrec || s_d->rec_never) s_d->fresh_rec = true;   // the list as it is known: its cards are made once Music has landed
    xSemaphoreGive(s_mu);
    use_log("music: built in %d ms", (int)((esp_timer_get_time() - t0) / 1000));
}
// A press of the side buttons that began in Music isn't over, or the volume screen its end showed is still to be dropped
// (music_tick): both need the panel
bool music_btn_held(void) { return s_btn_before >= 0 || s_vg_on; }
// Closed for a while (nav.c apps_free): the panel and all on it are deleted, and nothing here points at any of it. What stays is
// data: what plays, the rooms, the volume, the Recent list. music_hidden has given the pictures back, stopped the finger's timer
// and closed the Speakers sheet. Display lock held
void music_freed(void)
{
    gp_spring_stop(&s_off);
    if (s_btn_timer) lv_timer_delete(s_btn_timer);   // (it runs up to 4 s: past the close)
    if (s_drag_timer) lv_timer_delete(s_drag_timer);
    ui_backdrop_free(&s_bd);
    s_ring_w = RING_W;   // what that timer would have put back
    s_ring_knob = false;
    s_pend.ring = NULL;
    s_rec_half = false;
    GONE(s_btn_timer); GONE(s_drag_timer);
    GONE(s_panel); GONE(s_strip); GONE(s_page); GONE(s_dots); GONE(s_bd); GONE(s_bd_box); GONE(s_bub);
    GONE(s_art); GONE(s_art_ph); GONE(s_title); GONE(s_sub); GONE(s_note); GONE(s_title_sh); GONE(s_sub_sh);
    GONE(s_np_prev); GONE(s_np_play); GONE(s_np_play_l); GONE(s_np_next);
    GONE(s_ctl_room); GONE(s_shuf); GONE(s_play); GONE(s_play_l); GONE(s_prev); GONE(s_next); GONE(s_rep); GONE(s_rep_one);
    GONE(s_ring); GONE(s_btn_pill); GONE(s_btn_pill_l); GONE(s_vg); GONE(s_vg_num); GONE(s_vg_name); GONE(s_vg_hint);
    GONE(s_rec_list); GONE(s_rec_sub); GONE(s_rec_img); GONE(s_rec_img_id);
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
    uint32_t col[3];
    cover_cols(s_cfix, ART_N, col);
    backdrop_tint(col);
    s_cfix_shown = s_cfix_key;
    use_log("music cover: %d ms from open, source kept", (int)((esp_timer_get_time() - s_open_us) / 1000));
    s_open_us = 0;
}

void music_shown(void)
{
    audio_click_warm();   // its taps' clacks play at once
    s_snz.on = false;   // opened by hand: home again while it plays
    gp_spring_stop(&s_off);
    s_cur = PG_NOW;   // it always opens on Now playing
    strip_apply(NULL, -PAGE_W * PG_NOW);
    dots_show();
    lv_obj_scroll_to_y(s_rec_list, 0, LV_ANIM_OFF);
    pick_show(false);   // the Speakers sheet starts closed
    post_job(J_LIMITS, NULL, NULL);   // the rooms' limits, fresh from the Mac: on the worker, never holding the open up
    s_open = true;
    s_have_art[0] = 0;   // pictures were freed when it closed
    s_art_retry = 0;
    s_open_us = esp_timer_get_time();
    if (s_pend.on && s_pend.ask) { now_fill(); ask_cover(); }   // opened from its card in Messages: the request, not the last song
    else cover_from_block();   // the playing song's cover on the first frame, from the boot block
    // the bands again (freed on close), till a cover comes; not first and then the cover's over them (31 Dec: ~15 ms before the slide)
    if (!s_bg_have && !ui_backdrop_ready(&s_bd)) backdrop_tint(NULL);
    for (int i = 0; i < WANT_THUMBS; i++) { s_have_thumb[i][0] = 0; s_thumb_retry[i] = 0; }
    s_rec_from = 0;   // the list opens at the top
    if (!s_drag_timer) s_drag_timer = lv_timer_create(drag_tick, 15, NULL);
    post_job(J_STATE, NULL, NULL);
    post_job(J_RECENTS, NULL, NULL);
    use_log("music open: PSRAM free %u KB, largest %u", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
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
    pick_show(false);
    if (s_ring_held) ring_hold(false, 0);   // a hold ends with Music: no more volume from it
    vg_drop();   // the volume screen's block back at once
    s_vol_held = false;
    s_finger_down = false;   // its timer stops here: no finger is left "down" for next time
    if (s_drag_timer) { lv_timer_delete(s_drag_timer); s_drag_timer = NULL; }
    // the thumbnails back to PSRAM (Pals and the chat's backdrop need it); the art is kept
    size_t before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    lv_image_set_src(s_art, NULL);
    hide(s_art, true);
    // the playing song's cover into the boot block (never freed, never in the way); its own copy goes (27 Dec:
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
    // closed: every other picture and the kept JPEGs go, whatever the room (27 Dec; the playing cover is in the
    // boot block, the others come back from the card copy)
    pc_only(0);
    jpg_drop();
    for (int r = 0; r < MAX_REC; r++) if (s_rec_img[r]) lv_image_set_src(s_rec_img[r], NULL);
    for (int k = 0; k < THUMB_SLOTS; k++) pic_free(&s_thumb[k].px, &s_thumb[k].dsc);
    ESP_LOGI(TAG, "closed: pictures freed, the cover in its block; PSRAM free %u KB -> %u KB (largest %u KB)",
             (unsigned)(before / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}

// Perf runs (13 Dec): a page or the Speakers sheet shown as a swipe or a tap would, with no
// touch sent (a mis-aimed tap in Music could play something). Display lock held.
bool music_perf_show(const char *what)
{
    if (!s_open || !s_panel) return false;
    if (!strncmp(what, "musicpage ", 10)) { go_page(atoi(what + 10), 0); return true; }
    if (!strncmp(what, "musicsheet ", 11)) { pick_show(atoi(what + 11) != 0); return true; }   // perf_run: the Speakers sheet
    return false;
}

bool music_is_home(void) { return s_open && s_as_home; }

static bool home_wanted(void);
bool music_wants_home(void) { return s_d && s_open && (s_as_home || home_wanted()); }
bool music_off_now(void) { return s_open && (s_cur != PG_NOW || pick_open()); }
void music_to_now(void)   // display lock held
{
    if (!s_open) return;
    pick_show(false);
    if (s_cur != PG_NOW) go_page(PG_NOW, 0);
    s_as_home = true;
    ESP_LOGI(TAG, "idle with Sonos playing: back to Now playing (Music stays open)");
}

static bool home_wanted(void);
// The screen dims while Sonos plays: whatever's up (another Music page, the Speakers sheet, another
// app, the drawer, an idle chat) goes back to Now playing, and it dozes there (11 Dec).
// Called by main.c's screen timeout, display lock not held.
bool music_doze(void)
{
    if (!s_d || talk_busy() || !(s_open ? home_wanted() : home_open_wanted())) return false;   // closed: opens only for music playing
    nav_close_sheets();
    if (s_open) {
        bsp_display_lock(-1);
        pick_show(false);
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
static bool playing_now(void) { return sonos_test_on() ? false : s_d->any_playing || !strcmp(s_d->now.state, "playing"); }
// Now's music card: what the chosen group plays, or has paused, as last heard, however long ago (29 Dec: left out when old, it
// popped in once they answered). art_key: its cover (0: none)
bool music_now_line(char *title, size_t tn, char *where, size_t wn, uint32_t *art_key, bool *paused)
{
    if (!s_d || !s_mu || (sonos_test_on() && !s_keep)) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const mnow_t *w = sonos_test_on() && s_keep ? s_keep : &s_d->now;
    *paused = !strcmp(w->state, "paused");
    bool on = s_state_ms && w->ok && (*paused || !strcmp(w->state, "playing")) && (*w->title || *w->container);
    if (on) {
        snprintf(title, tn, "%s", *w->title ? w->title : w->container);
        music_where(where, wn, w->room, w->nmem);
        *art_key = *w->art ? music_pic_key(w->art) : 0;
    }
    xSemaphoreGive(s_mu);
    return on;
}
// The newest Recent, only while nothing plays anywhere. where: the speakers it will play on (J_PLAY: the ones Music
// controls now, not where it played before)
bool music_again_line(char *id, size_t in, char *title, size_t tn, char *where, size_t wn, uint32_t *art_key)
{
    if (!s_d || !s_mu) return false;
    char here[48];
    here_room(here, sizeof(here));
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const mrec_t *r = &s_d->rec[0];
    bool test = sonos_test_on() && s_keep;
    const mnow_t *w = test ? s_keep : &s_d->now;
    if (test) here[0] = 0;                   // (the worker controls the test's room now)
    bool on = !(test ? s_keep_plays : playing_now()) && s_d->nrec > 0 && *r->title;
    if (on) {
        snprintf(id, in, "%s", r->id);
        snprintf(title, tn, "%s", r->title);
        if (*w->room && !strcmp(w->room, *here ? here : w->room)) music_where(where, wn, w->room, w->nmem);
        else snprintf(where, wn, "%s", *here ? here : r->room);
        *art_key = *r->art ? music_pic_key(r->art) : 0;
    }
    xSemaphoreGive(s_mu);
    return on;
}
bool music_app_up(void) { return s_open; }
void music_now_refresh(int older_ms)   // what plays, if that was heard longer ago than this, and the Recent list if it was never read
{
    if (!s_d || talk_busy() || (s_state_ms && now_ms() - s_state_ms < older_ms && s_d->nrec)) return;
    post_job(J_STATE, NULL, NULL);
    if (!s_d->nrec) post_job(J_RECENTS, NULL, NULL);
}
// A cover side x side px with its own colour, the caller's to free; NULL: not here (yet), asked for once a song
uint16_t *music_now_cover(uint32_t key, int side, uint32_t *col)
{
    if (!key || !s_d) return NULL;
    uint16_t *px = NULL;
    bool ask = false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (s_nc.px && s_nc.key == key && s_nc.px_side == side) { px = s_nc.px; *col = s_nc.col; s_nc.px = NULL; s_nc.tried = 0; }
    else if (s_nc.tried != key) {
        const char *art = sonos_test_on() && s_keep && *s_keep->art && music_pic_key(s_keep->art) == key ? s_keep->art : *s_d->now.art && music_pic_key(s_d->now.art) == key ? s_d->now.art
                          : s_d->nrec && music_pic_key(s_d->rec[0].art) == key ? s_d->rec[0].art : "";
        if (*art) { snprintf(s_nc.want, sizeof(s_nc.want), "%s", art); s_nc.side = side; s_nc.tried = key; ask = true; }
    }
    xSemaphoreGive(s_mu);
    if (ask) post_job(J_NCOV, NULL, NULL);
    return px;
}
void music_now_cover_again(void)   // Now opened: one that failed last time is asked for again
{
    if (!s_mu) return;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_nc.tried = 0;
    xSemaphoreGive(s_mu);
}
bool music_again_trying(void) { return s_play_again && !s_play_res; }   // its second try
void music_again_why(char *out, size_t n) { if (!s_mu) return; xSemaphoreTake(s_mu, portMAX_DELAY); snprintf(out, n, "%s", s_play_why); xSemaphoreGive(s_mu); }
bool music_again_play(const char *id) { s_play_res = 0; s_play_again = false; return s_d && post_job(J_AGAIN, NULL, id); }
bool music_now_press(bool pause)   // Now's button (LVGL task): what it said, by Music's own way, never "the other one"
{
    music_press_t p = play_pressed(pause);
    atomic_store(&s_np_res, 0);
    if (p <= MUSIC_PRESS_PAUSE) play_send(pause);
    return p != MUSIC_PRESS_NOTHING;        // (else it's sent, or the music asked for goes on or comes once more)
}
int music_now_result(void) { return atomic_load(&s_np_res); }
int music_again_result(void) { return s_play_res; }   // 0 not yet, 1 it plays, -1 it didn't start (music_again_why), 2 something else was asked for
// Home's Sonos button (home_mic.c): only while something plays; the title and the room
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
// Opening Music as home takes music PLAYING right now (13 Dec):
// a group paused hours ago read as "paused" at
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

// the chosen group is idle but another room plays: the keychain follows that one (11 Dec),
// unless you're using it (you may have just picked the idle room to start something)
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
        bool calm = s_open && nav_music_on_top() && s_cur == PG_NOW && !pick_open() && !s_ring_held &&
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
    // dark (on battery: black but for the green dot, even with Sonos playing, 11 Dec):
    // Music neither opens, moves nor redraws, so nothing lights or wakes the screen. The worker
    // keeps listening; waking catches up (music_on_wake, and the doze already left Now playing up).
    if (app_screen_dark()) return;
    // home is Now playing while Sonos plays (mockup v5): waking, the idle return and leaving
    // any app all land on home, and home opens Music; stopped or paused 5 min: the pal again
    // dozing too: the dimmed screen is Now playing, not the sleeping pal (11 Dec)
    bool home = nav_on_home();
    s_home_idle = home && !s_open;
    home = home && !watch_active();   // Now or Alerts is over it
    if (s_snz.on) s_want_open = false;   // waking doesn't bring it back either
    if (!s_open && (app_alert_only() || cam_alert_showing() || !nav_still())) {   // it would come up behind the camera's player (30 Dec), or under a sheet that moves (31 Dec): after it
    } else if (s_want_open || (home && !talk_busy() && home_open_wanted())) {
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
    // (owner's test sheet #74, 12 Dec: a bit jerky)
    if (s_vg_on && (!s_open || !nav_music_on_top())) {   // a call or an alert over Music: the block back now
        bsp_display_lock(-1);
        if (s_vg_on) vg_drop();
        bsp_display_unlock();
    }
    if (s_vol_final >= 0 && !vol_in_flight()) {   // a held ring's last value: always sent, after the one on its way
        bsp_display_lock(-1);   // with drag_tick's sends (the LVGL task), one counter
        if (s_vol_final >= 0) send_volume("", s_vol_final, s_vol_from, s_vol_final_drag);
        s_vol_final = -1;
        bsp_display_unlock();
    }
#ifdef CONFIG_PUFFS_MUSIC_BENCH
    if (s_panel) { bsp_display_lock(-1); bench_poll(); bsp_display_unlock(); }   // the bench build's swipe bench
#endif
    if (s_panel && s_open && music_moving() && !nav_music_sliding() && !nav_sheet_busy()) {
        bsp_display_lock(-1);
        if (s_open && !nav_music_sliding() && !page_sliding()) take_song_pic();
        bsp_display_unlock();
    }
    if (s_panel && s_open && (music_moving() || nav_music_sliding() || nav_sheet_busy())) return;   // nor as it slides in, or out: a cover that came in then stood the
                                                                                                    // close still for 228 ms (30 Dec). Once it's gone, the cover is only kept
    if (s_panel && s_open && !nav_still()) return;   // nor while any other sheet or spring moves: the Speakers sheet, which none of those know, stood still for 217 ms (31 Dec)
    bsp_display_lock(-1);
    if (s_panel) rec_follow_scroll();
    take_pics();
    if (s_panel && s_open) {
        bubble_tick();
        xSemaphoreTake(s_mu, portMAX_DELAY);
        bool fn = s_d->fresh_now;
        s_d->fresh_now = false;
        xSemaphoreGive(s_mu);
        if (s_pend.on && s_pend.ask) {       // asked for by voice: till it plays, or doesn't
            music_ask_t st;
            bool mine = music_ask_status(&st) == s_pend.ask;
            if (mine && (st == MUSIC_ASK_PLAYING || st == MUSIC_ASK_SILENT)) music_zero_arm(&s_zero, now_ms());   // the order started it
            if (!mine || !ma_going(st)) { s_pend.on = false; fn = true; }
        } else if (s_pend.on && (s_play_res || now_ms() - s_pend.t0 > PEND_MAX_MS)) {   // the speakers answered
            ESP_LOGI(TAG, "recent: tap->%s %d ms", s_play_res > 0 ? "playing" : s_play_res < 0 ? "couldn't" : "no answer",
                     (int)(now_ms() - s_pend.t0));
            s_pend.on = false;   // the speakers' own state from here (or the error line)
            if (s_play_res == 1) music_zero_arm(&s_zero, now_ms());
            fn = true;
        }
        if (fn) {
            s_paused_since = music_paused_since(s_paused_since, s_prev_state, s_d->now.state, now_ms());
            if (*s_d->now.state) snprintf(s_prev_state, sizeof(s_prev_state), "%s", s_d->now.state);
            snooze_check();
            now_fill();
            ctrl_fill();
            spk_fill();   // in place, never in another order
            mc_follow();   // the chat's newest music card
            if (!*s_d->now.art && !s_pend.on) {
                hide(s_art, true);
                if (s_bg_have) { s_bg_have = false; backdrop_tint(NULL); }
            }
        }
    }
    else if (s_d->fresh_now) {   // closed: the paused clock still runs (home routing)
        s_d->fresh_now = false;
        s_paused_since = music_paused_since(s_paused_since, s_prev_state, s_d->now.state, now_ms());
            if (*s_d->now.state) snprintf(s_prev_state, sizeof(s_prev_state), "%s", s_d->now.state);
        snooze_check();
        mc_follow();   // the chat's newest music card (pause, skip)
    }
    if (s_mc.card && s_mc.playing && now_ms() - s_mc.drawn > 1000) mc_bar();   // its progress, once a second
    if (s_panel) zero_check();
    bsp_display_unlock();
    // The page you see is right by now. What it doesn't show comes after, each by itself: the lock let go in between, so a finger
    // or a sheet that begins waits for one of them at most
    if (s_d->fresh_rec && s_panel && s_open) {
        bsp_display_lock(-1);
        if (s_panel && s_open && nav_still() && rec_may()) {
            s_d->fresh_rec = false;   // (before it's read: a list that comes meanwhile is filled in next)
            if (!rec_fill()) s_d->fresh_rec = true;   // the next card in the next round
        }
        bsp_display_unlock();
    }
    if (s_panel && s_open && !ring_cache_fresh()) {
        bsp_display_lock(-1);
        if (s_panel && s_open && nav_still()) ring_cache_warm();   // the ring's picture, made again once the volume stands still
        bsp_display_unlock();
    }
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
    lv_obj_t *b = lv_event_get_target(e), *sym = lv_obj_get_child(b, 0);
    bool pause = sym && lv_obj_check_type(sym, &lv_label_class) && !strcmp(lv_label_get_text(sym), LV_SYMBOL_PAUSE);   // what it said
    if (play_pressed(pause) > MUSIC_PRESS_PAUSE) return;
    if (s_mc.card && lv_obj_get_parent(b) == s_mc.card) {   // the live card: flips at once, the speakers confirm
        s_mc.playing = !s_mc.playing;
        set_text(s_mc.btn_l, s_mc.playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
        s_mc.at = now_ms();
    }
    if (room && *room && strncmp(room, s_d->now.room, sizeof(s_d->now.room))) post_job(J_ROOM, "select", room);   // its group, not another
    play_send(pause);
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
    if (cJSON_IsNumber(JS(j, "ask"))) {      // asked for by voice: the thin one (29 Dec)
        bool now = cJSON_IsNumber(JS(j, "boot")) && (unsigned)JS(j, "boot")->valuedouble == ask_boot();
        lv_obj_t *a = music_ask_card_create(parent, now ? (unsigned)JS(j, "ask")->valueint : 0, cJSON_IsString(JS(j, "asked")) ? JS(j, "asked")->valuestring : "");
        cJSON_Delete(j);
        return a;
    }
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
    // glass cut the cover off and the right side ended short (16 Dec photo)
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
    lv_obj_set_style_text_color(sub, lv_color_hex(0xFFFFFF), 0);   // white, not grey (16 Dec)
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
    lv_obj_t *wl = one_line(label(line, &inter_semibold_17, 0xFFFFFF, where), 1);   // white (16 Dec)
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

int music_room_names(char *out, size_t n, int wait_ms)
{
    sp_zone_t *z = heap_caps_malloc(SP_MAX_ZONES * sizeof(*z), MALLOC_CAP_SPIRAM);
    char room[48];
    int c = 0;
    size_t k = 0;
    out[0] = 0;
    const int64_t end = now_ms() + wait_ms;
    for (bool asked = false; z && !(c = sd_zones(z, SP_MAX_ZONES, room, sizeof(room))) && s_q && now_ms() < end; vTaskDelay(pdMS_TO_TICKS(100)))
        if (!asked) asked = post_job(J_STATE, NULL, NULL);
    for (int i = 0; i < c && k < n; i++) k += snprintf(out + k, n - k, "%s%s", i ? "|" : "", z[i].name);
    heap_caps_free(z);
    return c;
}
void music_init(void)
{
#if CONFIG_PUFFS_MILESTONE >= 5
    if (s_q) return;
    s_vol_drag = esp_random() >> 8;   // not from 0 after a restart: the Mac keeps a drag's first levels for a minute, by its number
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
    xTaskCreatePinnedToCoreWithCaps(worker, "music", 10240, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM);
#endif
}
