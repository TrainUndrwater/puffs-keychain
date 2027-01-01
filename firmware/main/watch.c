// watch.c: Watching: the "waiting on you" queue from the Mac (mail and to-do), and the watches you start by voice.
// Since 11 Dec every conversation about them is in Messages: alerts arrive there as
// Puffs' messages with No / Yes, drafts are written and changed there, watches are set up there.
// This file keeps the badge, the posting of alerts into the chat, and the Watching app (manage only).
// (the header, watch.h, describes how it is used)
#include "ui_arcbar.h"
#include "saved_tick.h"
#include "watch.h"
#include "ota.h"         // ota_room_wait: an install lets go of its buffers first
#include "bigbuf.h"
#include "ui_shot.h"   // the pull's picture in bands
#include "ui_slide.h"  // UI_SLIDE_FLOOR_KB
#include "psram_top.h"   // psram_malloc_if_room (27 Dec)
#include "bigbuf_logic.h"   // BB_SIZE: a still in one frame block
#include "mem_note.h"
#include "ui_status.h"
#include "cam_alert.h"
#include "cam_own.h"
#include "cam_alert_logic.h"
#include "camplay.h"
#include "perf.h"
#include "esp_attr.h"
#include "esp_wifi.h"   // esp_wifi_sta_get_ap_info: connected? (camplayer_nostill)
#include "ui_press.h"
#include "ui_motion.h"
#include "ui_card.h"
#include "ui_backdrop.h"
#include "ui_gone.h"
#include "ui_cache.h"
#include "ui_drag.h"
#include "ui_sheet_pull.h"
#include "ui_grow.h"
#include "ui_meas.h"
#include "alerts_clear_logic.h"
#include "nvs.h"
#include "ui_fps.h"
#include "screen_pass.h"   // may_mark: a pass never marks an alert
#include "sprites.h"
#include "use_log.h"   // sprites_hold: the pal holds still under the pull
#include "drag_logic.h"
#include "now.h"
#include "now_logic.h"
#include "now_pic.h"   // NOW_COVER_W
#include "now_scroll.h"
#include "ui_status_logic.h"   // ui_bar_t: what home's bar was tapped on
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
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
#include "audio.h"
#include "avatar.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "nav.h"
#include "remind.h"
#include "gesture_physics.h"
#include "app.h"
#include "pwrsleep.h"
#include "sync.h"
#include "again.h"
#include "again_logic.h"
#include "mac_status.h"
#include "talk.h"
#include "live.h"
#include "voicechat.h"
#include "voicechat_face.h"
#include "home_mic.h"
#include "sdkconfig.h"
#include "core/lv_refr_private.h"          // the pull's one picture (pull_pic_take): lv_snapshot's own way, for three objects
#include "display/lv_display_private.h"
#include "indev/lv_indev_private.h"        // (pull_press_cb: one touch, begun again)

static const char *TAG = "watch";

LV_FONT_DECLARE(inter_semibold_16);
LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_regular_22);
LV_FONT_DECLARE(inter_regular_15);
LV_FONT_DECLARE(inter_semibold_15);
LV_FONT_DECLARE(inter_regular_17);
LV_FONT_DECLARE(inter_semibold_17);
LV_FONT_DECLARE(inter_regular_28);
LV_FONT_DECLARE(inter_bold_28);
LV_FONT_DECLARE(inter_semibold_24);
LV_FONT_DECLARE(inter_regular_23);

#define COL_ORANGE 0xFF9F0A
#define COL_PURPLE 0xAF52DE
#define COL_BLUE   0x0A84FF
#define COL_YELLOW 0xFFD60A
#define COL_GREY   0x8E8E93
#define COL_ROW    0x1C1C1E
#define COL_BTN    0x3A3A3C
// one button style everywhere (9 Dec): every no is red, every yes green
#define COL_NO     0xFF453A
#define COL_YES    0x30D158

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
// ------------------------------------------------------------------ data
#define MAX_ITEMS  12
#define MAX_DRAFTS 8
typedef struct { char id[24], title[48], source[12], question[640], to[40], kind[8], type[10]; int age; int64_t at; bool cam; } witem_t;   // question: the whole line (168 cut it mid-sentence, 11 Dec)
#define MAX_WATCHES 10
typedef struct { char id[16], title[48], line[96], status[168]; bool paused; } wwatch_t;   // your own watches (9 Dec)
typedef struct { char title[48], to[40]; bool done; int age; } wdraft_t;
static struct {
    witem_t items[MAX_ITEMS];
    int n, count;
    wdraft_t drafts[MAX_DRAFTS];
    int nd;
    wwatch_t watches[MAX_WATCHES];
    int nw;
    bool mail, todo, drafts_on;
    int every, last_check;
    char note[100];
    int64_t asof;   // the Mac's clock when it made this list (ms; 0: an older bridge)
    bool fresh;   // new data for the UI
} s_d;   // in PSRAM (extram.lf): its defaults are set in watch_init
static SemaphoreHandle_t s_mu;
static struct { char line[164], where[164]; } s_player;   // the camera player's words (s_mu)
static char s_player_id[24];                             // the last video opened
static volatile bool s_poll_now;

// ------------------------------------------------------------------ http
static esp_http_client_handle_t client(const char *path, esp_http_client_method_t m, int timeout,
                                       bool body, sync_seal_t **seal)
{
    char url[200];
    snprintf(url, sizeof(url), "%s%s", sync_bridge_url(), path);
    esp_http_client_config_t cfg = { .url = url, .method = m, .timeout_ms = timeout, .buffer_size = 2048 };
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    sync_http_auth(c, m, url, body, seal);
    return c;
}

// one request; body optional (head + body2 are sent back to back). Returns bytes read, -1 on failure.
// status (if not NULL): the HTTP status, 0 when nothing came back at all (no route, timeout)
static int request_once(const char *path, esp_http_client_method_t m, const void *head, int hlen,
                        const void *body2, int blen, char *out, int cap, int timeout, int *status, bool *left)
{
    *status = 0;
    *left = false;
    sync_seal_t *seal = NULL;
    if (hlen < 0) hlen = 0;
    if (blen < 0) blen = 0;
    esp_http_client_handle_t c = client(path, m, timeout, hlen + blen > 0, &seal);
    if (!c) return -1;
    int got = -1;
    // away from home the body goes out sealed (a little longer), and the answer is opened
    if (esp_http_client_open(c, sync_http_len(seal, hlen) + sync_http_len(seal, blen)) == ESP_OK) {
        *left = true;
        bool ok = sync_http_write(c, seal, head, hlen, blen == 0) && sync_http_write(c, seal, body2, blen, true);
        if (ok && esp_http_client_fetch_headers(c) >= 0) *status = esp_http_client_get_status_code(c);
        if (ok && esp_http_client_get_status_code(c) == 200) {
            got = 0;
            int k;
            while (got < cap - 1 && (k = sync_http_read(c, seal, out + got, cap - 1 - got)) > 0) got += k;
            out[got] = 0;
            if (!sync_http_complete(seal) && got < cap - 1) got = -1;   // cut short or forged: not an answer
        }
    }
    esp_http_client_cleanup(c);
    sync_http_done(&seal);
    return got;
}
static bool job_waits(void);
static int request_st(const char *path, esp_http_client_method_t m, const void *head, int hlen,
                      const void *body2, int blen, char *out, int cap, int timeout, int *status)
{
    const int64_t t0 = now_ms();
    int st;
    bool left;
    int got = request_once(path, m, head, hlen, body2, blen, out, cap, timeout, &st, &left);
    if (got < 0 && again_due(m == HTTP_METHOD_POST, path, t0, left, st, job_waits)) {   // lost in a Wi-Fi drop: once more, if it may be (again.h)
        const bool was = left;
        got = request_once(path, m, head, hlen, body2, blen, out, cap, timeout, &st, &left);
        again_said(m == HTTP_METHOD_POST, path, t0, was, got >= 0);
    }
    if (status) *status = st;
    return got;
}
static int request(const char *path, esp_http_client_method_t m, const void *head, int hlen,
                   const void *body2, int blen, char *out, int cap, int timeout)
{
    return request_st(path, m, head, hlen, body2, blen, out, cap, timeout, NULL);
}

static void copy_str(char *dst, size_t n, const cJSON *j)
{
    snprintf(dst, n, "%s", cJSON_IsString(j) ? j->valuestring : "");
}

// Perf runs (13 Dec): made-up alerts ("perf-1", ...) so a tap and a swipe-away can be timed
// without touching a real one. In memory only; while they are up the bridge's list is not
// taken in (so a real alert can never slide under the test's finger), and nothing about a
// "perf-" alert is ever sent to the bridge or spoken. They end by themselves after a minute.
static int64_t s_perf_until;
static bool perf_alert(const char *id) { return !strncmp(id, "perf-", 5); }
// 20 Dec: during a screen pass one of the person's alerts was cleared ("done"). Nothing the pass does
// may mark an alert: while it runs, every done / no is kept back, and which path tried says so in battery.log.
static bool may_mark(const char *id, const char *why)
{
    if (perf_alert(id)) return false;
    if (!screen_pass_running()) return true;
    use_log("st kept alert %.12s (%s)", id, why);
    return false;
}

// Camera alerts Puffs made itself while the Mac is off (nest.c, 22 Dec): kept here, the newest per camera, and merged
// into every list the Mac sends. The ids are the Mac's own for the same event, so its item replaces ours.
#define LOCAL_N 8               // (4 till 31 Dec: Puffs' reminders are here too)
static EXT_RAM_BSS_ATTR witem_t s_local[LOCAL_N];   // s_mu; a slot with no id is free
static int local_find(const char *id)               // s_mu held
{
    for (int i = 0; i < LOCAL_N; i++) if (*id && !strcmp(s_local[i].id, id)) return i;
    return -1;
}
// A camera alert plays full screen and goes, and that's that (30 Dec): it's in no list, no count and no bar. Only its
// words stay here a while, by its id, for the full screen itself and for Add context
#define CAMS_N 6
typedef struct { char id[24], line[48], where[164]; int64_t at; int age; } cams_t;
static EXT_RAM_BSS_ATTR cams_t s_cams[CAMS_N];      // s_mu; going round
static int cams_find(const char *id)                // s_mu held
{
    for (int i = 0; i < CAMS_N; i++) if (*id && !strcmp(s_cams[i].id, id)) return i;
    return -1;
}
static void cams_put(const witem_t *w)              // s_mu held: its words, or its new ones
{
    static int next;
    int k = cams_find(w->id);
    if (k < 0) k = next++ % CAMS_N;
    cams_t *c = &s_cams[k];
    const bool two = *w->title;
    strlcpy(c->id, w->id, sizeof(c->id));
    strlcpy(c->line, two ? w->title : w->question, sizeof(c->line));   // the words on top, the place (then the pal's line) under them
    strlcpy(c->where, two && *w->question && strcmp(w->question, w->title) ? w->question : w->source, sizeof(c->where));
    c->at = w->at;
    c->age = w->age;
    cam_own_seen(w->id, w->source, c->line, w->at, w >= s_local && w < s_local + LOCAL_N);   // the Cameras app's list, on the card
}
static bool cams_words(const char *id, char *line, size_t ln, char *where, size_t wn)   // s_mu held
{
    const int k = cams_find(id);
    if (k < 0) return false;
    strlcpy(line, s_cams[k].line, ln);
    strlcpy(where, s_cams[k].where, wn);
    return true;
}
static void local_cam_gone(const char *id)          // s_mu held
{
    const int k = local_find(id);
    if (k >= 0) s_local[k].id[0] = 0;
}
static bool local_has(const char *id)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool h = local_find(id) >= 0;
    xSemaphoreGive(s_mu);
    return h;
}
static int item_find(const char *id)                // s_mu held
{
    for (int i = 0; i < s_d.n; i++) if (!strcmp(s_d.items[i].id, id)) return i;
    return -1;
}
static void item_cut(int i)                         // s_mu held
{
    memmove(&s_d.items[i], &s_d.items[i + 1], (s_d.n - i - 1) * sizeof(witem_t));
    s_d.n--;
    if (s_d.count > 0) s_d.count--;
}
static void local_merge(bool from_mac)              // s_mu held; from_mac: s_d is the Mac's own list, just in
{
    for (int k = 0; k < LOCAL_N; k++) {
        witem_t *l = &s_local[k];
        if (!*l->id) continue;
        int at = item_find(l->id);
        if (l->cam) continue;              // in no list
        if (at >= 0 && from_mac) { l->id[0] = 0; continue; }   // the Mac knows it now
        if (at >= 0) { s_d.items[at] = *l; continue; }
        for (at = 0; at < s_d.n && s_d.items[at].at > l->at; at++) {}   // newest first
        if (at >= MAX_ITEMS) continue;
        if (s_d.n == MAX_ITEMS) s_d.n--;
        memmove(&s_d.items[at + 1], &s_d.items[at], (s_d.n - at) * sizeof(witem_t));
        s_d.items[at] = *l;
        s_d.n++;
        s_d.count++;
    }
}
static void local_drop(const char *id)              // answered, opened, swiped away or taken back
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int k = local_find(id), i = item_find(id);
    if (k >= 0) s_local[k].id[0] = 0;
    if (k >= 0) { if (i >= 0) item_cut(i); s_d.fresh = true; }
    xSemaphoreGive(s_mu);
    if (k >= 0 && remind_id(id)) remind_cards_changed();
}

// ---- Clear all (alerts_clear_logic.h): at the tap the alerts are set aside here, for the Undo; the Mac hears nothing
// until the 6 s are over, and then once, with the time of the list the owner saw: it drops what was waiting then,
// also past the 12 it sent, and nothing newer. s_ac and s_ac_keep: s_mu
typedef struct { witem_t items[MAX_ITEMS], local[LOCAL_N]; int n, count; } ackeep_t;
static aclear_t s_ac;
static ackeep_t *s_ac_keep;       // PSRAM, only while an Undo is up
static int64_t s_ac_nvs, s_ac_want;   // kept over a restart: as it is in flash, as it should be (ac_save)
static bool ac_on(void) { return s_ac.on; }
static bool ac_take(bool made_up)   // the tap: all of them set aside. false: no room for the Undo, nothing cleared
{
    ackeep_t *k = heap_caps_malloc(sizeof(*k), MALLOC_CAP_SPIRAM);
    if (!k) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    memcpy(k->items, s_d.items, sizeof(k->items));
    memcpy(k->local, s_local, sizeof(k->local));
    k->n = s_d.n;
    k->count = s_d.count;
    int own = 0;   // Puffs' own, and made-up ones: the Mac has neither
    for (int i = 0; i < s_d.n; i++) own += perf_alert(s_d.items[i].id) || local_find(s_d.items[i].id) >= 0;
    bool macs = s_d.count > own;
    s_d.n = s_d.count = 0;
    for (int i = 0; i < LOCAL_N; i++) if (!s_local[i].cam) s_local[i].id[0] = 0;
    s_ac_keep = k;
    aclear_tap(&s_ac, now_ms(), s_d.asof ? s_d.asof : (int64_t)time(NULL) * 1000, macs && !made_up);
    xSemaphoreGive(s_mu);
    use_log("alerts clear: %d of them, %s", k->count, macs ? made_up ? "a made-up touch, never sent" : "the Mac's too" : "none of the Mac's");
    return true;
}
static void ac_end(const char *why, bool undo)   // the Undo's tap, or its time over. Nothing when none is up
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool was = s_ac.on, sends = s_ac.send;
    if (!was) { xSemaphoreGive(s_mu); return; }
    ackeep_t *k = s_ac_keep;
    s_ac_keep = NULL;
    for (int i = 0; i < LOCAL_N && k && !undo; i++) if (remind_id(k->local[i].id)) remind_cards_changed();
    if (aclear_end(&s_ac, undo) && k) {
        // one of its own that came meanwhile stays: it is that camera's newest (local_put)
        for (int i = 0; i < LOCAL_N; i++) {
            if (!*k->local[i].id || k->local[i].cam) continue;
            int to = -1;
            bool newer = false;
            for (int j = 0; j < LOCAL_N; j++) {
                if (!*s_local[j].id) { if (to < 0) to = j; }
                else if (!strcmp(s_local[j].source, k->local[i].source)) newer = !remind_id(k->local[i].id);
            }
            if (!newer && to >= 0) { s_local[to] = k->local[i]; continue; }
            for (int j = 0; j < k->n; j++)
                if (!strcmp(k->items[j].id, k->local[i].id)) {
                    memmove(&k->items[j], &k->items[j + 1], (k->n - j - 1) * sizeof(witem_t));
                    k->n--;
                    k->count--;
                    break;
                }
        }
        memcpy(s_d.items, k->items, sizeof(s_d.items));
        s_d.n = k->n;
        s_d.count = k->count;
        local_merge(false);
    }
    s_d.fresh = true;
    s_poll_now = true;
    xSemaphoreGive(s_mu);
    heap_caps_free(k);
    use_log("alerts clear: %s, %s", why, undo ? "all back" : sends ? "to the Mac" : "nothing to send");
}
static bool ac_holds_list(void)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool h = aclear_holds_list(&s_ac);
    xSemaphoreGive(s_mu);
    return h;
}
static void ac_send(char *buf, int cap)   // the worker: the one request, tried again until the Mac has it
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int64_t at = aclear_send_now(&s_ac, now_ms()) ? s_ac.pending : 0;
    xSemaphoreGive(s_mu);
    if (!at) return;
    char path[64];
    int st = 0;
    snprintf(path, sizeof(path), "/watch/act?a=clear_all&at_ms=%lld", (long long)at);
    request_st(path, HTTP_METHOD_POST, NULL, 0, NULL, 0, buf, cap, 8000, &st);
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool over = aclear_answer(&s_ac, at, st, now_ms());
    s_ac_want = s_ac.pending;   // unsent: into flash (ac_save), so a restart sends it too
    xSemaphoreGive(s_mu);
    if (over) s_poll_now = true;
    use_log("alerts clear: the Mac %s (%d)", st == 200 ? "has it" : over ? "refused it, given up" : "didn't take it, again later", st);
}
static void ac_save(void)   // main task (watch_tick): flash can't be written from the worker's PSRAM stack
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int64_t want = s_ac_want;
    xSemaphoreGive(s_mu);
    if (want == s_ac_nvs) return;
    nvs_handle_t h;
    if (nvs_open("puffs", NVS_READWRITE, &h) != ESP_OK) return;
    if (want) nvs_set_i64(h, "alerts_clr", want); else nvs_erase_key(h, "alerts_clr");
    nvs_commit(h);
    nvs_close(h);
    s_ac_nvs = want;
}

// "Done" and "no" on an alert: kept till the Mac has them (again_logic.h). One lost in a drop brought the alert back. Not over a restart
static EXT_RAM_BSS_ATTR marks_t s_marks;   // the worker's alone
static void marks_send(char *buf, int cap)
{
    const mark_t *d = marks_due(&s_marks, now_ms());
    if (!d) return;
    const mark_t m = *d;
    char path[64];
    int st = 0;
    snprintf(path, sizeof(path), "/watch/act?id=%s&a=%s", m.id, m.a);
    request_st(path, HTTP_METHOD_POST, NULL, 0, NULL, 0, buf, cap, 8000, &st);
    const mark_end_t e = marks_answer(&s_marks, m.id, st, now_ms());
    if (e != MARK_KEPT) s_poll_now = true;
    if (e != MARK_HAS_IT || m.tries)
        use_log("alert %s: the Mac %s (%d), try %d, %d ms after the tap", m.a, e == MARK_HAS_IT ? "has it" : e == MARK_KEPT ? "didn't get it, again later" : "refused it, given up",
                st, m.tries + 1, (int)(now_ms() - m.since));
}

static void parse_summary(const char *buf)
{
    if (now_ms() < s_perf_until) return;
    cJSON *j = cJSON_Parse(buf);
    if (!j) return;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (aclear_holds_list(&s_ac)) {   // asked for before the tap, or before the Mac heard of it: it still has them all
        xSemaphoreGive(s_mu);
        cJSON_Delete(j);
        return;
    }
    const cJSON *asof = cJSON_GetObjectItem(j, "now_ms");
    s_d.asof = cJSON_IsNumber(asof) ? (int64_t)asof->valuedouble : 0;
    const cJSON *cnt = cJSON_GetObjectItem(j, "count"), *items = cJSON_GetObjectItem(j, "items"), *it;
    s_d.count = cJSON_IsNumber(cnt) ? cnt->valueint : 0;
    s_d.n = 0;
    static EXT_RAM_BSS_ATTR witem_t one;
    cJSON_ArrayForEach(it, items) {
        witem_t *w = &one;
        copy_str(w->id, sizeof(w->id), cJSON_GetObjectItem(it, "id"));
        copy_str(w->title, sizeof(w->title), cJSON_GetObjectItem(it, "title"));
        copy_str(w->source, sizeof(w->source), cJSON_GetObjectItem(it, "source"));
        copy_str(w->question, sizeof(w->question), cJSON_GetObjectItem(it, "question"));
        copy_str(w->to, sizeof(w->to), cJSON_GetObjectItem(it, "to"));
        copy_str(w->kind, sizeof(w->kind), cJSON_GetObjectItem(it, "kind"));
        copy_str(w->type, sizeof(w->type), cJSON_GetObjectItem(it, "type"));
        const cJSON *a = cJSON_GetObjectItem(it, "age_min");
        w->age = cJSON_IsNumber(a) ? a->valueint : 0;
        const cJSON *at = cJSON_GetObjectItem(it, "at");   // the Mac's exact time (epoch s); age_min alone drifted
        w->at = cJSON_IsNumber(at) ? (int64_t)at->valuedouble : 0;
        const cJSON *cam = cJSON_GetObjectItem(it, "camera");
        w->cam = cJSON_IsString(cam) && *cam->valuestring;
        if (w->cam) {                      // in no list, nor in the Mac's count
            cams_put(w);
            local_cam_gone(w->id);         // the Mac has it now: ours goes
        } else if (marks_has(&s_marks, w->id)) {   // done here, the Mac hasn't heard yet
            if (s_d.count > 0) s_d.count--;
        } else if (s_d.n < MAX_ITEMS) s_d.items[s_d.n++] = *w;
    }
    s_d.nd = 0;
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(j, "drafts")) {
        if (s_d.nd >= MAX_DRAFTS) break;
        wdraft_t *d = &s_d.drafts[s_d.nd++];
        copy_str(d->title, sizeof(d->title), cJSON_GetObjectItem(it, "title"));
        copy_str(d->to, sizeof(d->to), cJSON_GetObjectItem(it, "to"));
        d->done = cJSON_IsTrue(cJSON_GetObjectItem(it, "done"));
        const cJSON *a = cJSON_GetObjectItem(it, "age_min");
        d->age = cJSON_IsNumber(a) ? a->valueint : 0;
    }
    s_d.nw = 0;
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(j, "watches")) {
        if (s_d.nw >= MAX_WATCHES) break;
        wwatch_t *w = &s_d.watches[s_d.nw++];
        copy_str(w->id, sizeof(w->id), cJSON_GetObjectItem(it, "id"));
        copy_str(w->title, sizeof(w->title), cJSON_GetObjectItem(it, "title"));
        copy_str(w->line, sizeof(w->line), cJSON_GetObjectItem(it, "line"));
        copy_str(w->status, sizeof(w->status), cJSON_GetObjectItem(it, "status"));
        char *q = strstr(w->status, " Stop watching it?");   // the old card's question: not on the page
        if (q) *q = 0;
        w->paused = cJSON_IsTrue(cJSON_GetObjectItem(it, "paused"));
    }
    const cJSON *st = cJSON_GetObjectItem(j, "settings");
    if (st) {
        s_d.mail = !cJSON_IsFalse(cJSON_GetObjectItem(st, "mail"));
        s_d.todo = !cJSON_IsFalse(cJSON_GetObjectItem(st, "todo"));
        s_d.drafts_on = !cJSON_IsFalse(cJSON_GetObjectItem(st, "drafts"));
        const cJSON *e = cJSON_GetObjectItem(st, "every");
        if (cJSON_IsNumber(e)) s_d.every = e->valueint;
    }
    const cJSON *lc = cJSON_GetObjectItem(j, "last_check_min");
    s_d.last_check = cJSON_IsNumber(lc) ? lc->valueint : -1;
    const cJSON *notes = cJSON_GetObjectItem(j, "notes");
    copy_str(s_d.note, sizeof(s_d.note), cJSON_IsArray(notes) ? cJSON_GetArrayItem(notes, 0) : NULL);
    local_merge(true);
    s_d.fresh = true;
    xSemaphoreGive(s_mu);
    cJSON_Delete(j);
}

// ------------------------------------------------------------------ worker
typedef enum { J_SAY, J_ACT, J_SETTINGS, J_CAMERA, J_PENDING, J_WAKE, J_CAMSTILL, J_PLAYER, J_CAMNEW, J_CACHE, J_LOCAL, J_REMIND } jkind_t;   // J_WAKE: a clip started, fetch now
typedef struct { jkind_t k; char id[24]; char arg[48]; } job_t;
static QueueHandle_t s_q;
static volatile bool s_front;     // a video you opened waits: a clip being saved stops at its next frame
static char s_player_id[24];      // the newest one opened (s_mu)

static void post_job(jkind_t k, const char *id, const char *arg)
{
    job_t j = { .k = k };
    snprintf(j.id, sizeof(j.id), "%s", id ? id : "");
    snprintf(j.arg, sizeof(j.arg), "%s", arg ? arg : "");
    if (!s_q) return;
    if (k != J_PLAYER && k != J_CACHE) { xQueueSend(s_q, &j, 0); return; }
    // the video on (or coming onto) the screen: ahead of whatever else waits (20 Dec: 3.2 s open, never moved)
    if (k == J_PLAYER) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        strlcpy(s_player_id, j.id, sizeof(s_player_id));
        xSemaphoreGive(s_mu);
    }
    s_front = true;
    if (xQueueSendToFront(s_q, &j, 0) != pdTRUE) { s_front = false; use_log("camera clip: no room in the worker's queue"); }
}

static volatile bool s_speaking, s_say_stop;
void watch_hush(void)
{
    s_say_stop = true;
    if (s_speaking) audio_speaker_on(false);
    talk_quiet();
    live_stop_by("a video's sound");   // a live call too: the video has the sound now
}

// an alert's question, spoken as it lands in the chat (the bridge also notes that
// it was shown there, so a bare "yes" by voice answers this one)
static void say(const char *id, const char *what)
{
    char path[96];
    snprintf(path, sizeof(path), "/watch/say?id=%s&what=%s", id, what);
    const int cap = 16000 * 2 * 12;
    char *clip = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!clip) return;
    s_say_stop = false;
    int got = request(path, HTTP_METHOD_GET, NULL, 0, NULL, 0, clip, cap, 15000);
    if (got >= 2 && !s_say_stop && !talk_busy() && !live_busy() && !audio_incognito()) {   // never into a live call
        s_speaking = true;
        audio_speaker_on(true);
        // a fifth of a second at a time, so a tap or a press stops it at once
        const int16_t *pcm = (const int16_t *)clip;
        size_t n = got / 2, step = 3200;
        for (size_t o = 0; o < n && !talk_busy() && !s_say_stop; o += step) audio_play(pcm + o, n - o < step ? n - o : step);
        audio_speaker_on(false);
        s_speaking = false;
    }
    heap_caps_free(clip);
}

// A camera alert the bridge just told us about: its card (the list, now) and its picture,
// handed to cam_alert.c, which shows it full screen if home is free
static char s_cam_last[24];   // the last camera alert offered here (a 5-minute check never replays it)
// Its card in Messages is made only by Add context; that card's still, from the worker to watch_tick (s_mu)
static struct { char id[24], sub[164]; uint16_t *px; } s_cam_px;
static void cam_px_stash(const char *id, uint16_t *px, const char *sub)   // worker: px taken
{
    uint16_t *old = NULL;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (s_cam_px.px && strcmp(s_cam_px.id, id)) old = s_cam_px.px, s_cam_px.px = NULL;   // an older one not yet in: dropped
    if (px) { if (s_cam_px.px) old = s_cam_px.px; s_cam_px.px = px; }
    snprintf(s_cam_px.id, sizeof(s_cam_px.id), "%s", id);
    snprintf(s_cam_px.sub, sizeof(s_cam_px.sub), "%s", sub ? sub : "");
    xSemaphoreGive(s_mu);
    if (old) heap_caps_free(old);
}
// The alert's one sharp picture: a JPEG at the screen's exact size, decoded (any task; NULL if none)
// card: the SD card had it; st: the Mac's HTTP status when it was asked (0: never connected, -1: not asked)
// side: NULL for a CAM_STILL_PX picture (a card's). The player's: one of the clip's own CAM_ALERT_PX buffers with the
// still decoded straight into it, if it fits by the slide's own rule (camplay_reserve), and *side says which came.
#define STILL_FULL_BYTES ((size_t)CAM_ALERT_PX * CAM_ALERT_PX * 2 + 16)
_Static_assert(STILL_FULL_BYTES <= BB_SIZE, "a CAM_ALERT_PX still fits one of the face's frame blocks");
static uint16_t *still_px(bool player, bool lent, bool *full)   // the picture's buffer as things are now (NULL: no room)
{
    *full = false;
    size_t bb_free = 0, bb_largest = 0;
    if (player) bigbuf_room(&bb_free, &bb_largest);   // the Alerts picture's block, just let go, counts (and a free frame block)
    // lent: the face's own block for it (cam_alert_make_room_still), the player's room comes when it lands
    if (player && (lent || camplay_fits(bb_free, bb_largest, CAM_ALERT_PX, 1))) {
        uint16_t *p = bigbuf_get(STILL_FULL_BYTES, false);
        if (p) { *full = true; return p; }
    }
    return heap_caps_aligned_alloc(16, CAM_STILL_PX * CAM_STILL_PX * 2 + 16, MALLOC_CAP_SPIRAM);
}
// The player's still when there's no room for it as things are (26-27 Dec: 7 of 9 "no picture in 30 s", PSRAM's
// largest 49-240 KB with the face's frame blocks held): the face let its frames go only once the player was up, and
// the player came up only with its picture. Now what the player lets go when it lands goes first, held for it
// (cam_alert_make_room: given back if no player opens), once the Mac has the still (or not even its JPEG fits)
// 27 Dec: when only the picture's block is missing (the JPEG in hand), the face holds the frame it shows and lends one
// of its two frame blocks (430 KB, one is 434 KB) instead of letting both go: home was blank ~1 s before the player
#define STILL_ROOM_WAIT_MS 1000
static bool still_room_wait(bool one)   // true: the room is there (one: the block lent; else the face let go)
{
    sprites_poke();   // the light dot polls slowly
    for (int w = 0; w < STILL_ROOM_WAIT_MS; w += 10) {
        if (one ? sprites_one_state() != 0 : sprites_frames_released()) break;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return one ? sprites_one_state() == 1 : sprites_frames_released();
}
static uint16_t *camera_still(const char *id, bool *card, int *st, int *side)
{
    if (side) *side = CAM_STILL_PX;
    if (card) *card = false;
    if (st) *st = -1;
    if (!id || !cam_alert_id_ok(id)) return NULL;
    const int jcap = 128 * 1024;
    bool full = false, from_card = false, room = false, one = false, borrowed = false;
    uint16_t *px = NULL;
    uint8_t *jpg = NULL;
    int n = 0;
    for (int round = 0; round < 2; round++) {
        if (round) {   // a second look only for the player, and only when room is what's missing
            if (!side || (jpg && (n <= 4 || px))) break;
            if (jpg) one = cam_alert_make_room_still(STILL_FULL_BYTES);   // (false: the whole room was made)
            else cam_alert_make_room(true);   // the JPEG's 128 KB too: the face's stills and read-ahead go
            if (!still_room_wait(one) && one) {   // the face said no, or not in time: the whole room
                one = false;
                cam_alert_make_room(true);
                still_room_wait(false);
            }
            room = true;
        }
        // the player's (28 Dec): the JPEG first, then the face's other frame block for the picture. Taken before it, the
        // picture was a third 424 KB beside the face's pair, and what came to be during the clip stayed right after it
        // (8:44: 1.4 MB free in four pieces, the largest 576 KB). Not in a call: the face may be talking on home
        bool later = side && !round && !talk_busy() && !live_busy();
        if (!px && !later) px = still_px(side != NULL, one, &full);   // the picture first, the bigger block, then the JPEG's 128 KB
        // only with room (27 Dec: 9 failed 128 KB asks after a clip took PSRAM to 99 KB, each one giving away the
        // last-resort block)
        if (!jpg) jpg = psram_malloc_if_room(jcap, PSRAM_ROOM_SPARE);
        if (!jpg && px) { bigbuf_drop(px); px = NULL; jpg = psram_malloc_if_room(jcap, PSRAM_ROOM_SPARE); }   // the JPEG at least
        if (jpg && n <= 4) {
            char path[64];
            snprintf(path, sizeof(path), "/camera/frame?id=%s&f=still", id);
            n = camplay_still_read(id, jpg, jcap);   // the SD card first (saved when it arrived)
            from_card = n > 4;
            if (card) *card = from_card;
            if (!from_card && !local_has(id)) n = request_st(path, HTTP_METHOD_GET, NULL, 0, NULL, 0, (char *)jpg, jcap, 6000, st);
        }
        if (later && jpg && n > 4) {
            one = cam_alert_borrow_still(STILL_FULL_BYTES);
            if (one && !still_room_wait(true)) { one = false; cam_alert_make_room(false); }   // not in time: the face moves on
            borrowed = one;
            px = still_px(true, one, &full);
        }
        if (px && jpg && n > 4) break;
    }
    static char s_noroom[24];   // 26 Dec: "no picture in 30 s" with PSRAM's largest 240 KB, and nothing said why
    if ((!px || !jpg) && (room || !side) && strcmp(s_noroom, id)) {
        snprintf(s_noroom, sizeof(s_noroom), "%s", id);
        use_log("camera %s: no room for its still%s: PSRAM free %u KB, largest %u", id, room ? " (face let go)" : "",
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    } else if (room && px && jpg) use_log("camera %s: room made for its still (%s), %d px", id, one ? "one frame block, the face held" : "the face let go first",
                                          full ? CAM_ALERT_PX : CAM_STILL_PX);
    if (px && !(jpg && n > 4 && (full ? camplay_decode_still_full(jpg, n, px) : camplay_decode_still(jpg, n, px)))) { bigbuf_put(px); px = NULL; }
    else if (px && !from_card) camplay_still_save(id, jpg, n);   // once: Messages and replays read the card
    if (jpg) heap_caps_free(jpg);
    if (!px && borrowed) cam_alert_make_room(false);   // no picture after all: the face has its block back
    if (px && full) *side = CAM_ALERT_PX;
    return px;
}
uint16_t *watch_camera_still(const char *id) { return camera_still(id, NULL, NULL, NULL); }
uint16_t *watch_camera_still_full(const char *id, int *side) { return camera_still(id, NULL, NULL, side); }
int watch_bridge_get(const char *path, uint8_t *out, int cap, int timeout_ms, int *status)
{
    return request_st(path, HTTP_METHOD_GET, NULL, 0, NULL, 0, (char *)out, cap, timeout_ms, status);
}

// The bridge pokes twice (18 Dec, camera-still-live.png): first with Google's words
// alone (~2 s), then when the still and Claude's line are ready. First poke: the words at once,
// then the still if it's there already. Later pokes for the same alert: the update.
// The last alerts that got their picture: a check from the dot never plays one of these again (21 Dec)
// ...nor after a restart (an install's): in RTC memory, as the Mac still has the last one waiting then (30 Dec: seen, then again
// 18 s after each install)
#define CAM_GOT_SET 0xCA3607A1u
static RTC_NOINIT_ATTR char s_cam_got[8][24];
static RTC_NOINIT_ATTR uint32_t s_cam_got_n, s_cam_got_set;
static bool cam_got(const char *id)
{
    if (s_cam_got_set != CAM_GOT_SET) {   // power came on: what's there is noise
        memset(s_cam_got, 0, sizeof(s_cam_got));
        s_cam_got_n = 0;
        s_cam_got_set = CAM_GOT_SET;
    }
    for (int i = 0; i < 8; i++) s_cam_got[i][sizeof(s_cam_got[0]) - 1] = 0;
    for (int i = 0; i < 8; i++) if (!strcmp(s_cam_got[i], id)) return true;
    return false;
}
static volatile bool s_cam_fetch;   // an alert's picture or clip is being fetched: an install keeps out of its memory (ota.c)
bool watch_cam_fetching(void) { return s_cam_fetch; }
static bool camera_job(const char *id, char *buf, int cap)   // true: nothing more to fetch (its picture is in, or it's gone)
{
    bool again = !strcmp(s_cam_last, id);
    snprintf(s_cam_last, sizeof(s_cam_last), "%s", id);
    bool local = local_has(id);   // Puffs' own (the Mac is off): nothing to ask it
    int got = local ? 0 : request("/watch", HTTP_METHOD_GET, NULL, 0, NULL, 0, buf, cap, 6000);
    if (got > 0) parse_summary(buf);
    char where[164] = "", line[164] = "";
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const bool found = cams_words(id, line, sizeof(line), where, sizeof(where));
    xSemaphoreGive(s_mu);
    if (!found) { ESP_LOGW(TAG, "camera %s: nothing known of it", id); return got > 0; }
    s_cam_fetch = true;
    if (!again) cam_alert_offer(id, where, line, NULL);   // the words now; the square shimmers
    ota_room_wait();   // an install under way gives its 2 x 256 KB back first (30 Dec: no room for the still or the clip)
    int side;
    uint16_t *px = watch_camera_still_full(id, &side);   // the still, if the Mac has it yet (it pokes again when it does)
    if (!px) ESP_LOGI(TAG, "camera %s: no still yet", id);
    if (px || again) cam_alert_update(id, where, line, px, side);
    // its clip onto the SD card now (the Mac made it with the still): opening it plays at once, and
    // the full screen's clip, waiting on this worker meanwhile, then reads the card (18 Dec)
    if (px && !cam_got(id)) snprintf(s_cam_got[s_cam_got_n++ % 8], sizeof(s_cam_got[0]), "%s", id);
    if (px) camplay_cache(id);
    s_cam_fetch = false;
    return px != NULL;
}

// Puffs' own camera alerts (nest.c, any task). at: the event's time, 0: now. pop: full screen too, as the Mac's poke
static void local_put(const char *id, const char *where, const char *line, int64_t at, bool cam)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int k = local_find(id);
    for (int i = 0; i < LOCAL_N && k < 0; i++) if (*s_local[i].id && !strcmp(s_local[i].source, where)) k = i;   // the newest per camera, as on the Mac
    for (int i = 0; i < LOCAL_N && k < 0; i++) if (!*s_local[i].id) k = i;
    for (int i = 1, o = 0; i <= LOCAL_N && k < 0; i++) { if (i == LOCAL_N) k = o; else if (s_local[i].at < s_local[o].at) o = i; }
    witem_t *w = &s_local[k];
    if (*w->id && strcmp(w->id, id)) { int i = item_find(w->id); if (i >= 0) item_cut(i); }
    memset(w, 0, sizeof(*w));
    strlcpy(w->id, id, sizeof(w->id));
    strlcpy(w->title, line, sizeof(w->title));
    strlcpy(w->source, where, sizeof(w->source));
    strlcpy(w->question, cam ? where : line, sizeof(w->question));
    strlcpy(w->kind, "hit", sizeof(w->kind));
    strlcpy(w->type, "watch", sizeof(w->type));
    w->at = at ? at : time(NULL);
    w->cam = cam;
    if (cam) cams_put(w);
    else { local_merge(false); s_d.fresh = true; }
    xSemaphoreGive(s_mu);
}
// "Full screen alerts" off: in the lists and on Now as one of the Mac's then, no full screen, no wake, no buzz
static bool s_cam_practice;
static void cam_pop(const char *id, bool tell)
{
    if (!s_cam_practice && cam_own_full()) post_job(J_LOCAL, id, "");
    else if (tell) use_log("camera alert %s: in the list only (Full screen alerts is off)", id);
}
void watch_cam_local(const char *id, const char *where, const char *line, int64_t at, bool pop)
{
    local_put(id, where, line, at, pop);
    if (pop) cam_pop(id, true);
}
// A reminder or timer that went off (remind.c): the to-do's card, Snooze and Done under it in Messages
void watch_reminder(const char *id, const char *title, const char *line, int64_t at)
{
    if (!s_mu) return;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int k = local_find(id);
    for (int i = 0; i < LOCAL_N && k < 0; i++) if (!*s_local[i].id) k = i;
    for (int i = 1, o = 0; i <= LOCAL_N && k < 0; i++) { if (i == LOCAL_N) k = o; else if (s_local[i].at < s_local[o].at) o = i; }
    witem_t *w = &s_local[k];
    if (*w->id && strcmp(w->id, id)) { int i = item_find(w->id); if (i >= 0) item_cut(i); }
    memset(w, 0, sizeof(*w));
    strlcpy(w->id, id, sizeof(w->id));
    strlcpy(w->title, title, sizeof(w->title));
    strlcpy(w->source, "Reminder", sizeof(w->source));
    strlcpy(w->question, line, sizeof(w->question));
    strlcpy(w->kind, "hit", sizeof(w->kind));
    strlcpy(w->type, "todo", sizeof(w->type));
    w->at = at;
    local_merge(false);
    s_d.fresh = true;
    xSemaphoreGive(s_mu);
}
bool watch_reminder_up(const char *id)   // not put away: cleared with an Undo still up is not yet
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool up = local_find(id) >= 0;
    for (int i = 0; i < LOCAL_N && s_ac_keep && !up; i++) up = !strcmp(s_ac_keep->local[i].id, id);
    xSemaphoreGive(s_mu);
    return up;
}
void watch_reminders_job(void) { post_job(J_REMIND, "", ""); }
void watch_cam_local_more(const char *id, const char *line, bool pic)   // its picture, or better words
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int k = local_find(id);
    if (k >= 0) {
        if (line) strlcpy(s_local[k].title, line, sizeof(s_local[k].title));
        strlcpy(s_local[k].question, s_local[k].source, sizeof(s_local[k].question));
        if (!pic) strlcat(s_local[k].question, " - no picture", sizeof(s_local[k].question));
        cams_put(&s_local[k]);
    }
    xSemaphoreGive(s_mu);
    if (k >= 0) cam_pop(id, false);   // gone meanwhile (swiped away, or the Mac has it): nothing
}
void watch_cam_local_drop(const char *id)
{
    local_drop(id);
    cam_own_drop(id);
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const int k = cams_find(id);
    if (k >= 0) s_cams[k].id[0] = 0;
    xSemaphoreGive(s_mu);
}
bool watch_cam_known(const char *id)   // the Mac showed it, or it was here
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool k = cams_find(id) >= 0 || !strcmp(s_cam_last, id) || cam_got(id);
    xSemaphoreGive(s_mu);
    return k;
}

bool watch_about_words(const char *id, char *out, size_t n)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const int k = cams_find(id), i = item_find(id);
    if (k >= 0) snprintf(out, n, "%s%s%s", s_cams[k].where, *s_cams[k].where ? ": " : "", s_cams[k].line);
    else if (i >= 0) strlcpy(out, s_d.items[i].question, n);
    else if (n) *out = 0;
    xSemaphoreGive(s_mu);
    return k >= 0 || i >= 0;
}

int watch_request(const char *path, bool post, char *out, int cap, int timeout_ms)
{
    return request(path, post ? HTTP_METHOD_POST : HTTP_METHOD_GET, NULL, 0, NULL, 0, out, cap, timeout_ms);
}
int watch_request_st(const char *path, char *out, int cap, int timeout_ms, int *status)
{
    return request_st(path, HTTP_METHOD_GET, NULL, 0, NULL, 0, out, cap, timeout_ms, status);
}

// A clip's frames in one answer, each handed to `each` as it is in (31 Dec: a request a frame cost ~140 ms more than its
// bytes: a connection, a signature, the last packet's wait). "PCF1", how many frames the clip has (2 bytes), then
// each one's length (4) and its JPEG. A Mac from before it answers with the one picture: total 0
static bool read_n(esp_http_client_handle_t c, sync_seal_t *seal, char *out, int n)
{
    int got = 0, k;
    while (got < n && (k = sync_http_read(c, seal, out + got, n - got)) > 0) got += k;
    return got == n;
}
void watch_request_frames(const char *path, int first, char *buf, int cap, int timeout_ms, int *status, watch_frame_fn each, void *ctx)
{
    *status = 0;
    sync_seal_t *seal = NULL;
    esp_http_client_handle_t c = client(path, HTTP_METHOD_GET, timeout_ms, false, &seal);
    if (!c) return;
    if (esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 &&
        (*status = esp_http_client_get_status_code(c)) == 200 && read_n(c, seal, buf, 6)) {
        const uint8_t *b = (const uint8_t *)buf;
        if (!memcmp(buf, "PCF1", 4)) {
            const int total = b[4] | b[5] << 8;
            for (int i = first; i < total && read_n(c, seal, buf, 4); i++) {
                const uint32_t n = b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24;
                if (n <= 4 || n > (uint32_t)cap || !read_n(c, seal, buf, (int)n) || !each(ctx, i, total, buf, (int)n)) break;
            }
        } else {
            int got = 6, k;
            while (got < cap && (k = sync_http_read(c, seal, buf + got, cap - got)) > 0) got += k;
            if (sync_http_complete(seal)) each(ctx, first, 0, buf, got);   // (cut short or forged: not a picture)
        }
    }
    esp_http_client_cleanup(c);
    sync_http_done(&seal);
}

int watch_post_bin(const char *path, const void *body, int len, char *out, int cap, int timeout_ms)
{
    return request(path, HTTP_METHOD_POST, NULL, 0, body, len, out, cap, timeout_ms);
}

int watch_post(const char *path, const char *body, char *out, int cap, int timeout_ms)
{
    return request(path, HTTP_METHOD_POST, body, body ? (int)strlen(body) : 0, NULL, 0, out, cap, timeout_ms);
}

// A camera event in the /status check-in (mac_status.c; 19 Dec): the Mac can't reach the keychain
// to poke it, so the check-in carries the newest one; played once (the worker checks s_cam_last).
static volatile bool s_night;
void watch_night(bool on) { s_night = on; }
bool watch_is_night(void) { return s_night; }
void watch_camera_seen(const char *id)
{
    if (id && !s_night && cam_alert_id_ok(id)) post_job(J_CAMNEW, id, "");
}

// Resting on battery with Wi-Fi off (18 Dec): main.c brings Wi-Fi up every 5
// minutes and asks here; an alert the bridge meant for the full screen in the last 10 minutes,
// not yet offered, goes through camera_job as if it had just been poked (it wakes the screen)
#define CAM_CHECK_TRIES    5      // within main.c's CAM_WINDOW_MS
#define CAM_CHECK_RETRY_MS 2000
static void pending_ask(char *buf, int cap)
{
    int got = -1;
    for (int i = 0; i < 3 && got <= 0; i++) {   // Wi-Fi came up this second: the first try can fail
        if (i) vTaskDelay(pdMS_TO_TICKS(700));
        got = request("/camera/pending", HTTP_METHOD_GET, NULL, 0, NULL, 0, buf, cap, 5000);
    }
    if (got <= 0) { use_log("camera check: no answer from the Mac"); return; }
    cJSON *j = cJSON_Parse(buf);
    const cJSON *idj = j ? cJSON_GetObjectItem(j, "id") : NULL;
    char id[24] = "";
    if (cJSON_IsString(idj)) snprintf(id, sizeof(id), "%s", idj->valuestring);
    cJSON_Delete(j);
    if (!*id || !cam_alert_id_ok(id)) { use_log("camera check: nothing waiting"); return; }
    if (cam_got(id)) { use_log("camera check: %s waiting, already shown", id); return; }
    // The screen wakes only once its picture is here, and Wi-Fi goes off as this returns: so stay until it is (21 Dec:
    // a check 14 s after an alert left without it, and the screen stayed dark). A poke may have had its words already.
    s_cam_last[0] = 0;
    bool in = camera_job(id, buf, cap);
    int tries = 1;
    for (; !in && tries < CAM_CHECK_TRIES; tries++) {
        vTaskDelay(pdMS_TO_TICKS(CAM_CHECK_RETRY_MS));
        in = camera_job(id, buf, cap);
    }
    use_log("camera check: %s waiting, %s after %d tries", id, cam_got(id) ? "picture in, to the screen" : in ? "taken back" : "no picture", tries);
}
// From the check-in (the Mac's poke can't reach the keychain): the words come ~6 s before the still, and the held
// check-in doesn't end for the still (same id), so ask again until it's in (26 Dec: 3 of 5 alerts stayed the card,
// "no picture in 30 s", the still ready on the Mac 6 s after the words). Not the first try only, as before.
#define CAM_NEW_TRIES 8   // ~15 s, inside cam_alert's CAM_STILL_WAIT_MS
static void camnew_job(const char *id, char *buf, int cap)
{
    bool in = camera_job(id, buf, cap);
    int tries = 1;
    for (; !in && tries < CAM_NEW_TRIES; tries++) {
        vTaskDelay(pdMS_TO_TICKS(CAM_CHECK_RETRY_MS));
        in = camera_job(id, buf, cap);
    }
    if (tries > 1) use_log("camera new %s: %s after %d tries", id, cam_got(id) ? "picture in" : in ? "taken back" : "no picture", tries);
}
// counted when a check is over, answered or not (and after a new alert is up): main.c turns the
// green dot's Wi-Fi back off then instead of after a fixed 25 s (19 Dec: option 2)
static volatile int s_cam_checks;
int watch_camera_checks_done(void) { return s_cam_checks; }
static void pending_job(char *buf, int cap)
{
    pending_ask(buf, cap);
    s_cam_checks++;
}
void watch_camera_check(void) { post_job(J_PENDING, "", ""); }
void watch_poll_soon(void) { s_poll_now = true; }   // a Bluetooth nudge about a new alert (main.c)

void watch_camera(const char *what)
{
    char id[24];
    if (cam_alert_parse(what, id, sizeof(id))) post_job(J_CAMERA, id, "");
}

static void wake_worker(void) { post_job(J_WAKE, "", ""); }
void watch_cache_clip(const char *id) { post_job(J_CACHE, id, ""); }

static volatile int s_doing = -1;   // the job it's on; -1 waiting, -2 its own look at the Mac
static volatile int64_t s_doing_at;
static void doing(int k) { s_doing_at = now_ms(); s_doing = k; }
const char *watch_worker_doing(int *ms)
{
    static const char *const N[] = { "a spoken turn", "an answer", "settings", "a camera alert", "missed alerts", "a frame", "a still", "a video's still", "a new alert", "a clip's download", "its own alert", "the reminders' file" };
    int k = s_doing;
    *ms = (int)(now_ms() - s_doing_at);
    return k == -2 ? "asking the Mac" : k >= 0 && k < (int)(sizeof(N) / sizeof(N[0])) ? N[k] : "waiting";
}
// Clips ahead of time (20 Dec: a Today video had no clip on the SD card). One is saved when its alert arrives;
// a download cut short, or an alert that came while the keychain was away, was never tried again. On USB power with
// the screen resting, today's rows (/camera/app, the newest 8) are gone through and whatever is missing is saved.
#define AHEAD_MS (5 * 60000)
static bool s_ahead;        // the worker's saving ahead now (worker only)
static int64_t s_ahead_at = 60000;   // the first look a minute after boot
static bool ahead_ok(void)
{
    return sync_connected() && !talk_busy() && !live_busy() && !app_on_battery() && !app_screen_awake() && !cam_alert_showing();
}
static bool clip_yield(void)   // camplay_cache asks before every frame
{
    return s_front || (s_ahead && (uxQueueMessagesWaiting(s_q) || !ahead_ok()));
}
static void clips_ahead(char *buf, int cap)
{
    s_ahead_at = now_ms() + AHEAD_MS;
    if (request("/camera/app", HTTP_METHOD_GET, NULL, 0, NULL, 0, buf, cap, 6000) <= 0) return;
    cam_own_mac(buf);
    cJSON *j = cJSON_Parse(buf);
    const cJSON *it;
    s_ahead = true;
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(j, "today")) {
        const cJSON *id = cJSON_GetObjectItem(it, "id");
        if (!cJSON_IsString(id) || !cJSON_IsTrue(cJSON_GetObjectItem(it, "pic"))) continue;
        if (clip_yield()) { s_ahead_at = now_ms() + 15000; break; }   // the rest once it's quiet again
        camplay_cache(id->valuestring);
    }
    s_ahead = false;
    cJSON_Delete(j);
}

static bool job_waits(void) { return s_q && uxQueueMessagesWaiting(s_q); }   // a newer tap, say
// "donetest N": Done on an alert nobody has, N seconds from now, for a try in "callsim drop" (the Mac says yes to any id)
static void done_practice(void *arg) { (void)arg; if (may_mark("test-none", "donetest")) post_job(J_ACT, "test-none", "done"); }
bool watch_done_said(const char *id)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const bool there = id && *id && item_find(id) >= 0;
    xSemaphoreGive(s_mu);
    if (there && may_mark(id, "said in a talk")) { post_job(J_ACT, id, "done"); return true; }
    return false;
}
bool watch_done_practice(int s)
{
    static esp_timer_handle_t t;
    const esp_timer_create_args_t a = { .callback = done_practice, .name = "donetest" };
    if (s < 0 || s > 60 || (!t && esp_timer_create(&a, &t) != ESP_OK)) return false;
    esp_timer_stop(t);
    return esp_timer_start_once(t, (uint64_t)s * 1000000) == ESP_OK;
}

bool watch_cam_practice(int n)
{
    static const char ID[] = "c0000000000";
    if (!n) { watch_cam_local_drop(ID); return true; }
    s_cam_practice = true;
    watch_cam_local(ID, "Test camera", "Someone at the test door", time(NULL), true);
    s_cam_practice = false;
    return true;
}

static void worker(void *arg)
{
    #define WBUF 16384   // twelve items with whole questions
    char *buf = heap_caps_malloc(WBUF, MALLOC_CAP_SPIRAM);
    job_t j;
    int64_t next_poll = 15000;
    for (;;) {
        doing(-1);
        if (xQueueReceive(s_q, &j, pdMS_TO_TICKS(pwrsleep_light_on() ? 1000 : camplay_wait_ms())) != pdTRUE) {
            camplay_fetch();   // a camera clip on screen: its next frame, when due
            if (cam_alert_showing() && !talk_busy()) camplay_cache_later();   // its still came before its clip was made
            {   // no clips any more (18 Dec: a still + Live): old clips age off the card
                static int64_t pruned_at = -3600000;
                if (now_ms() - pruned_at > 3600000 && !talk_busy()) { pruned_at = now_ms(); camplay_cache_prune(); }
            }
            now_ready();
            if (sync_connected()) ac_send(buf, WBUF);   // before a list is asked for
            cam_own_tick(buf, WBUF, s_night);
            if (sync_connected() && !s_night && !mac_known_offline()) marks_send(buf, WBUF);   // (the Mac off: no 8 s wait every 30 s)
            if (!s_night && (s_poll_now || now_ms() > next_poll) && !ac_holds_list() && sync_connected() && !talk_busy()) {
                s_poll_now = false;
                doing(-2);
                next_poll = now_ms() + (pwrsleep_light_on() ? 300000 : 60000);   // the bridge does the real checking; this is cheap
                int got = request("/watch", HTTP_METHOD_GET, NULL, 0, NULL, 0, buf, WBUF, 6000);
                if (got > 0) parse_summary(buf);
            }
            if (now_ms() > s_ahead_at && ahead_ok()) { doing(J_CACHE); clips_ahead(buf, WBUF); }
            continue;
        }
        if (j.k == J_PLAYER || j.k == J_CACHE) s_front = false;
        char path[112];
        doing(j.k);
        switch (j.k) {
        case J_SAY:
            say(j.id, j.arg);
            break;
        case J_LOCAL:
            camera_job(j.id, buf, WBUF);
            break;
        case J_REMIND:
            remind_job();
            break;
        case J_ACT:
            if (local_has(j.id)) { local_drop(j.id); break; }   // Puffs' own: the Mac never had it
            if (mark_is(j.arg)) { marks_add(&s_marks, j.id, j.arg, now_ms()); marks_send(buf, WBUF); break; }
            snprintf(path, sizeof(path), "/watch/act?id=%s&a=%s", j.id, j.arg);
            request(path, HTTP_METHOD_POST, NULL, 0, NULL, 0, buf, WBUF, 8000);
            s_poll_now = true;
            break;
        case J_SETTINGS:
            request("/watch/settings", HTTP_METHOD_POST, j.arg, strlen(j.arg), NULL, 0, buf, WBUF, 8000);
            s_poll_now = true;
            break;
        case J_CAMERA:
            camera_job(j.id, buf, WBUF);
            break;
        case J_PENDING:
            pending_job(buf, WBUF);
            break;
        case J_CAMNEW:   // from the check-in: only if it isn't the one played last; then until its still is in
            if (strcmp(s_cam_last, j.id)) camnew_job(j.id, buf, WBUF);
            break;
        case J_WAKE:
            camplay_fetch();
            break;
        case J_CACHE:   // Cameras' player: on this task, which also plays it (one JPEG buffer for both)
            camplay_cache(j.id);
            break;
        case J_PLAYER: {   // the camera player: the still from the SD card, then its clip (cam_alert.c)
            char line[164], where[164];
            xSemaphoreTake(s_mu, portMAX_DELAY);
            bool newest = !strcmp(s_player_id, j.id);
            strlcpy(line, s_player.line, sizeof(line));
            strlcpy(where, s_player.where, sizeof(where));
            xSemaphoreGive(s_mu);
            if (!newest) break;   // two quick taps: the front of the queue has the last one first, never the older over it
            bool card;
            int st, side;
            uint16_t *still = camera_still(j.id, &card, &st, &side);
            if (!still) {   // the player opens on "No picture this time": why, in battery.log (19 Dec)
                wifi_ap_record_t ap;
                perf_note("{\"k\":\"camplayer_nostill\",\"id\":\"%s\",\"sd\":%s,\"http\":%d,\"wifi\":%s}", j.id,
                          card ? "true" : "false", st, esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? "true" : "false");
            }
            cam_alert_play(j.id, where, line, still, side);
            camplay_cache(j.id);   // its clip onto the card if it isn't yet: the player starts it once there
            break;
        }
        case J_CAMSTILL: {   // a Messages card opened or opening: its still again, from the SD card
            int64_t t0 = esp_timer_get_time();
            uint16_t *px = watch_camera_still(j.id);
            ESP_LOGI(TAG, "camera %s: still for its card %s in %d ms", j.id, px ? "decoded" : "missing", (int)((esp_timer_get_time() - t0) / 1000));
            cam_px_stash(j.id, px, "");
            break;
        }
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
    lv_obj_add_flag(o, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

static void hide(lv_obj_t *o, bool h) { if (o) { if (h) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); } }

// pressed: shrinks to ~92%, springs back on release (9 Dec)
// Buttons grow and shrink by their drawn size (transform width/height), not
// by a scale transform: a scaled widget is drawn through an extra layer in
// strips, which tore and clipped its left side mid-bounce (9 Dec).
// v: size in 1/256 (256 = as built).
// the press feel and the act-after-the-pop tap are ui_press.c (shared with every screen)

static lv_obj_t *button(lv_obj_t *parent, int w, int h, uint32_t color, const char *text, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = box(parent, w, h, LV_RADIUS_CIRCLE, color);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_add_flag(parent, LV_OBJ_FLAG_OVERFLOW_VISIBLE);   // the bounce may grow past its row: don't clip it
    ui_press_add_then(b, cb, ud);
    lv_obj_t *l = label(b, &inter_semibold_22, 0xFFFFFF, text);
    lv_obj_center(l);
    return b;
}

static const char *age_text(int min, char *buf, size_t n)
{
    if (min < 1) snprintf(buf, n, "just now");
    else if (min < 60) snprintf(buf, n, "%d min ago", min);
    else if (min < 48 * 60) snprintf(buf, n, "%d h ago", min / 60);
    else snprintf(buf, n, "%d days ago", min / 1440);
    return buf;
}

// ------------------------------------------------------------------ state
typedef enum { W_NONE, W_LIST } wview_t;
static wview_t s_view;
static lv_obj_t *s_tile_badge, *s_tile_badge_n;
static lv_obj_t *s_list;
static lv_obj_t *s_list_strip;
static lv_obj_t *s_stack_bg;   // the stack's gradient (stack_backdrop)

static int64_t s_closed_ms;
bool watch_active(void) { return s_view != W_NONE; }
static int s_list_page_now(void);
bool watch_alerts_open(void) { return s_view == W_LIST && s_list_page_now() == 3; }
// closed in the last 400 ms: the finger that closed it isn't a tap on home (no hearts)
bool watch_just_closed(void) { return now_ms() - s_closed_ms < 400; }
// all conversation is in Messages now: BOOT and the mic are never Watching's
bool watch_wants_boot(void) { return false; }
void watch_boot(void) {}
bool watch_speaking(void) { return s_speaking; }
bool watch_listening(void) { return false; }
bool watch_working(void) { return false; }

static void close_all(void);
static const char *s_close_why;   // why Alerts is closing, for its log line (close_all)

// ------------------------------------------------------------------ alerts in the chat
// The badge opens the stack of alert cards (11 Dec); tapping one opens
// Messages with only that alert, as Puffs' message with three buttons that suit it.
#define POSTED_MAX 32
static char s_posted[POSTED_MAX][24];
static int s_posted_n;
static void mark_posted(const char *id)
{
    strlcpy(s_posted[s_posted_n % POSTED_MAX], id, sizeof(s_posted[0]));
    s_posted_n++;
}
// The two answers for each kind of alert (the third button is always Ask):
// red side first, green second (11 Dec)
static void alert_words(const char *type, const char **no, const char **yes)
{
    if (!strcmp(type, "invite"))     { *no = "Decline";       *yes = "Accept"; }
    else if (!strcmp(type, "reply")) { *no = "Skip";          *yes = "Draft reply"; }
    else if (!strcmp(type, "todo"))  { *no = "Snooze";        *yes = "Done"; }
    else if (!strcmp(type, "watch")) { *no = "Stop watching"; *yes = "Got it"; }
    else                             { *no = "No";            *yes = "Yes"; }
}
static char s_open_alert[24];   // the alert tapped in the stack: posted once Messages can take it
static bool s_open_listen;      // ...then the mic opens about it (Tell Puffs), instead of the pal reading it
// the chat may be mid-turn (then it waits)
// tools/seed_test_watches.py's alerts: ids "test-…"; real ones never start so
static bool is_test_alert(const char *id) { return !strncmp(id, "test-", 5); }

static const char *alert_age(int age_min, int64_t at, char *buf, size_t n);
static void cam_card_tick(void)            // Add context's card: its still, once it's there
{
    uint16_t *px = NULL;
    char sid[24] = "", sub[164] = "";
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (*s_cam_px.id && nav_chat_camera_has(s_cam_px.id)) {
        px = s_cam_px.px; s_cam_px.px = NULL;
        strlcpy(sid, s_cam_px.id, sizeof(sid));
        strlcpy(sub, s_cam_px.sub, sizeof(sub));
        s_cam_px.id[0] = 0;
    }
    xSemaphoreGive(s_mu);
    if (*sid) nav_chat_camera_set(sid, px, sub);
}

static void post_alerts(void)
{
    if (!*s_open_alert || !nav_chat_settled() || talk_busy()) return;   // never mid-slide
    char id[24] = "", q[640], type[10] = "", title[48] = "", sub[164] = "", when[24] = "";
    bool cam = false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (int i = 0; i < s_d.n; i++)
        if (!strcmp(s_d.items[i].id, s_open_alert)) {
            strlcpy(id, s_d.items[i].id, sizeof(id));
            // a test alert says so in Messages too (11 Dec)
            snprintf(q, sizeof(q), "%s%s", is_test_alert(s_d.items[i].id) ? "TEST: " : "", s_d.items[i].question);
            strlcpy(type, s_d.items[i].type, sizeof(type));
            break;
        }
    const int k = *id ? -1 : cams_find(s_open_alert);
    if (k >= 0) {                          // a camera's, by Add context: in no list, but its words are here
        cam = true;
        strlcpy(id, s_cams[k].id, sizeof(id));
        strlcpy(title, s_cams[k].line, sizeof(title));
        strlcpy(sub, s_cams[k].where, sizeof(sub));
        alert_age(s_cams[k].age, s_cams[k].at, when, sizeof(when));
    }
    xSemaphoreGive(s_mu);
    if (!*id) {   // answered or gone meanwhile (open_alert resets s_open_listen)
        if (s_open_listen) nav_chat_tap_inject(s_open_alert, "Ask");   // Tell Puffs on an older video: the Mac still knows it
        s_open_listen = false;
        s_open_alert[0] = 0;
        return;
    }
    const char *no, *yes;
    alert_words(type, &no, &yes);
    // its card is there as the full screen folded into it, or is made now
    if (cam && nav_chat_camera_has(id)) nav_chat_camera_focus(id);
    else if (cam ? !nav_chat_camera(id, title, sub, when, true) : !nav_chat_alert3(id, q, no, yes, "Ask")) return;
    if (cam && !nav_chat_camera_has_px(id)) post_job(J_CAMSTILL, id, "");   // from the SD card
    s_open_alert[0] = 0;
    mark_posted(id);
    ESP_LOGI(TAG, "alert %s posted in Messages", id);
    if (remind_id(id) && !s_open_listen) return;   // the Mac doesn't have it to read out
    if (s_open_listen) {   // Tell Puffs: the mic opens about it, as its Ask would
        s_open_listen = false;
        nav_chat_tap_inject(id, "Ask");
    } else if (!perf_alert(id) && !screen_pass_running()) post_job(J_SAY, id, "q&chat=1");   // a pass never has the pal read one out
}

// Open Messages with one alert in it (a card in the stack, a row in the list)
// The gradient sits on home's own screen, in front of all on it, while Alerts is open (20 Dec: LVGL draws the active
// screen in full under the top layer every frame, its cover check never looking up there, so every scroll frame
// drew home's clock face under the gradient too). On the screen the gradient covers: LVGL draws it and nothing
// of home. Back on the top layer before anything of the screen's own comes in over it (Messages pushed in, a
// sheet or app opening: nav calls watch_backdrop_lift), and when Alerts closes.
static void backdrop_on_screen(bool on)
{
    if (!s_stack_bg) return;
    lv_obj_t *want = on ? lv_screen_active() : lv_layer_top();
    if (!want) return;
    if (lv_obj_get_parent(s_stack_bg) != want) lv_obj_set_parent(s_stack_bg, want);
    if (on) lv_obj_move_foreground(s_stack_bg);
    else lv_obj_move_background(s_stack_bg);
}

static void push_begin(void), push_under(int32_t x), push_done(void);   // below, with the pull's picture
// One camera player, stills everywhere else (19 Dec; camera-one-player mockup):
// a camera alert tapped in the stack (or its pill) and a still tapped in Messages open the full
// screen player over where you are, never Messages. Opening it clears the alert from the stack.
// The screen pass (19 Dec, after two crashes from the player swapping screens): the newest camera alert
// (none had its clip on the card yet, so not only those), in the player, exactly as a tap opens it but marking nothing (no J_ACT "done": the
// alert stays in the stack). Silent: the player only shows pictures. False when there is none to play.
bool watch_test_player(void)
{
    char id[24] = "", line[164] = "", where[164] = "";
    int64_t best = -1;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (int i = 0; i < CAMS_N; i++) {
        if (!*s_cams[i].id || s_cams[i].at <= best) continue;   // its still and clip as Cameras gets them
        best = s_cams[i].at;
        strlcpy(id, s_cams[i].id, sizeof(id));
        cams_words(id, line, sizeof(line), where, sizeof(where));
    }
    if (*id) {
        strlcpy(s_player.line, line, sizeof(s_player.line));
        strlcpy(s_player.where, where, sizeof(s_player.where));
    }
    xSemaphoreGive(s_mu);
    if (!*id && camplay_newest_cached(id, sizeof(id))) {   // none in the stack: the newest clip on the card
        xSemaphoreTake(s_mu, portMAX_DELAY);
        s_player.line[0] = s_player.where[0] = 0;
        xSemaphoreGive(s_mu);
    }
    if (!*id || !cam_alert_id_ok(id)) return false;
    ESP_LOGI(TAG, "screen pass: camera %s in the player (marks nothing)", id);
    post_job(J_PLAYER, id, "");
    return true;
}

void watch_open_camera(const char *id, const char *line, const char *where)
{
    if (!id || !cam_alert_id_ok(id)) return;
    watch_hush();   // never Puffs' voice under a video (20 Dec)
    xSemaphoreTake(s_mu, portMAX_DELAY);
    strlcpy(s_player.line, line ? line : "", sizeof(s_player.line));
    strlcpy(s_player.where, where ? where : "", sizeof(s_player.where));
    strlcpy(s_player_id, id, sizeof(s_player_id));
    xSemaphoreGive(s_mu);
    post_job(J_PLAYER, id, "");
    if (may_mark(id, "player opened")) post_job(J_ACT, id, "done");
    ESP_LOGI(TAG, "camera alert %s: the player", id);
}
static void open_alert_messages(const char *id)
{
    strlcpy(s_open_alert, id, sizeof(s_open_alert));
    s_open_listen = false;
    // from the list or the stack: pushed in from the right (17 Dec); else dropped in as before
    if (s_view == W_NONE || !nav_chat_push(push_begin, push_under, push_done, NULL)) {
        close_all();
        nav_chat_show();
    }   // watch_tick posts it once Messages is open and quiet
    ESP_LOGI(TAG, "alert %s opened in Messages", id);
}
static void open_alert_stack(void);

void watch_camera_prefetch(const char *id) { if (id && *id) post_job(J_CAMSTILL, id, ""); }   // nav: Messages opening
void watch_open_alert_id(const char *id) { open_alert_messages(id); }
void watch_open_alert_messages(const char *id) { open_alert_messages(id); }   // the player swiped up: Messages, at this alert
void watch_open_alert_listen(const char *id) { open_alert_messages(id); s_open_listen = true; }   // Tell Puffs: Messages, listening

void watch_open_card(int index)   // (kept for callers): the alert at that place in the stack
{
    char id[24] = "";
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (index >= 0 && index < s_d.n) strlcpy(id, s_d.items[index].id, sizeof(id));
    xSemaphoreGive(s_mu);
    if (*id) open_alert_messages(id);
    else open_alert_stack();
}

// a watch set up in a reply: Cancel / Watch it under it, in Messages (11 Dec).
// The plan is already Puffs' reply above, so only the two pills; they go in once the
// reply has finished typing out (watch_tick).
static char s_prop_pending[24];
void watch_propose_gone(void)
{
    s_prop_pending[0] = 0;
    nav_chat_watch_pills_gone();
}
void watch_answer(const char *id, bool yes) { post_job(J_ACT, id, yes ? "confirm" : "cancel"); }
void watch_propose(const char *id, const char *heard, const char *plan)
{
    (void)heard;
    snprintf(s_prop_pending, sizeof(s_prop_pending), "%s", id);
    if (!nav_chat_open()) nav_chat_show();
    ESP_LOGI(TAG, "watch %s proposed (%d chars of plan): Cancel / Watch it in Messages", s_prop_pending, plan ? (int)strlen(plan) : 0);
}

// a reply's email draft is shown and changed in Messages (main.c); nothing to open here
// ------------------------------------------------------------------ badge (the Alerts app's icon)
void watch_attach_tile_badge(lv_obj_t *tile)
{
    s_tile_badge = box(lv_obj_get_parent(tile), 30, 30, LV_RADIUS_CIRCLE, 0xFF3B30);   // iPhone red
    lv_obj_set_width(s_tile_badge, LV_SIZE_CONTENT);   // a pill: grows for 10+
    lv_obj_set_style_min_width(s_tile_badge, 30, 0);
    lv_obj_set_style_pad_hor(s_tile_badge, 8, 0);
    lv_obj_align_to(s_tile_badge, tile, LV_ALIGN_TOP_RIGHT, 9, -9);
    s_tile_badge_n = label(s_tile_badge, &inter_semibold_16, 0xFFFFFF, "0");
    lv_obj_center(s_tile_badge_n);
    hide(s_tile_badge, true);
}

// ------------------------------------------------------------------ list (the Watching app: manage only)
enum { P_ALERTS = 3, P_NOW = 4 };
static int s_list_page;   // 0: Watching, 1: its settings, 2: one watch, P_ALERTS, P_NOW (the one sheet from the top: a pull down on home)
static int s_list_page_now(void) { return s_list_page; }
static int s_sel;         // the watch on page 2
static bool s_sheet_drag;   // a finger-tracked swipe has this touch (ui_sheet_pull)
static const ui_sheet_pull_t NOW_PULL, APP_PULL;   // below
static const char *page_name(void);
static void open_from_below(int page);
static int64_t s_pull_quiet_until;   // a card pressed before this (just after a pull went back up) is no tap
static bool s_going;        // it is on its way out
static bool s_pulling;      // the pull down from home is bringing the list in (watch_pull_*): ui_sheet_pull keeps off
// What the list shows was built from: opening again with nothing new skips the rebuild (Alerts jank, 19 Dec)
static bool s_list_stale = true;
static int s_filled_page = -1;
static bool s_filled_grad;
static int64_t s_filled_ms;
static void list_fill(void);
__attribute__((unused))   // no row any more (iOS redesign 10): new watches are set up by asking Puffs
static void new_watch_cb(lv_event_t *e)   // set up in Messages: say what to watch
{
    (void)e;
    ESP_LOGI(TAG, "+ New watch: to Messages");
    close_all();
    nav_chat_show();
    nav_chat_alert("new", "What should I keep an eye on? Hold the button and tell me.", NULL, NULL);
}
static void pause_cb(lv_event_t *e)
{
    (void)e;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool ok = s_sel < s_d.nw;
    char id[16] = "";
    bool now_paused = false;
    if (ok) {
        wwatch_t *w = &s_d.watches[s_sel];
        w->paused = !w->paused;   // shown at once; the next poll confirms
        now_paused = w->paused;
        strlcpy(id, w->id, sizeof(id));
    }
    xSemaphoreGive(s_mu);
    if (!ok) return;
    ESP_LOGI(TAG, "watch %s: %s", id, now_paused ? "paused" : "resumed");
    post_job(J_ACT, id, now_paused ? "pause" : "resume");
    list_fill();
}
static void delete_cb(lv_event_t *e)
{
    (void)e;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool ok = s_sel < s_d.nw;
    char id[16] = "";
    if (ok) {
        strlcpy(id, s_d.watches[s_sel].id, sizeof(id));
        memmove(&s_d.watches[s_sel], &s_d.watches[s_sel + 1], (s_d.nw - s_sel - 1) * sizeof(wwatch_t));
        s_d.nw--;
    }
    xSemaphoreGive(s_mu);
    if (!ok) return;
    ESP_LOGI(TAG, "watch %s: deleted", id);
    post_job(J_ACT, id, "stop");
    s_list_page = 0;
    list_fill();
}
// A flick that closes slides away like the swipe (20 Dec):
// the flick up (LVGL's gesture, when the list could still scroll so ui_sheet_pull
// left it to the list) called close_all() at once. Now every close is one picture sliding off from where it is,
// with the flick's speed: up for Now (a top sheet), down for Alerts and Watching (bottom sheets).
static float s_sw_y;
static void (close_lift_begin)(void), (sw_apply)(void *o, int32_t v), (sw_done_close)(void *o);   // below
static void flick_close(const char *why)
{
    if (s_view == W_NONE || s_pulling || gp_spring_running(&s_sw_y)) return;
    bool up = s_list_page == P_NOW;
    s_close_why = why;
    close_lift_begin();        // one picture, the pal held under it
    avatar_cover(false);
    gp_spring(&s_sw_y, sw_apply, sw_done_close, s_sw_y, up ? -466 : 466, up ? -DRAG_SHEET_VMAX : DRAG_SHEET_VMAX,
              DRAG_SHEET_RESPONSE, DRAG_SHEET_DAMPING);
    gp_spring_leaves(&s_sw_y);
}
static void list_gesture_cb(lv_event_t *e)
{
    (void)e;
    if (s_sheet_drag) return;   // the finger-tracked swipe handles it
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
    if (d == LV_DIR_TOP && s_list_page == P_NOW) { if (now_scroll_end()) flick_close("flick up"); }   // the others close by their pull down (ui_sheet_pull)
    else if (d == LV_DIR_RIGHT && (s_list_page == 1 || s_list_page == 2)) { s_list_page = 0; list_fill(); }   // back one level
    else if (d == LV_DIR_RIGHT || d == LV_DIR_LEFT) flick_close("sideways flick");
}

static void list_switch_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    const char *key = lv_event_get_user_data(e);
    char js[48];
    snprintf(js, sizeof(js), "{\"%s\": %s}", key, lv_obj_has_state(sw, LV_STATE_CHECKED) ? "true" : "false");
    post_job(J_SETTINGS, NULL, js);
}

// Muse-style pages (9 Dec): plain black, edge to edge with a little
// padding (clipped by the round screen at the top and bottom is fine), Inter,
// warm icons, grey values, greyscale toggles. The orange dot is the only colour.
#define W_PAD   20
#define W_ICON  0xE9B48C
static void list_page_cb(lv_event_t *e)
{
    s_list_page = (int)(intptr_t)lv_event_get_user_data(e);
    s_d.fresh = true;
    list_fill();
    lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);
}
// The list pages over the gradient backdrop (alerts, Watching and its pages): the black boxes
// that hold a title or a line of text are see-through there (13 Dec),
// and text straight on the gradient gets Music's faint shadow.
static bool over_gradient(void);
static lv_obj_t *on_gradient(lv_obj_t *holder)
{
    if (over_gradient()) lv_obj_set_style_bg_opa(holder, LV_OPA_TRANSP, 0);
    return holder;
}
static lv_obj_t *shadowed(lv_obj_t *l)
{
    if (over_gradient()) ui_backdrop_text_shadow(l);
    return l;
}
static lv_obj_t *row(lv_obj_t *parent, int h)
{
    lv_obj_t *r = on_gradient(box(parent, 466, h, 0, 0x000000));
    lv_obj_add_flag(r, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    return r;
}
static void page_title(lv_obj_t *parent, const char *text, bool back)
{
    lv_obj_t *h = on_gradient(box(parent, 466, 64, 0, 0x000000));
    lv_obj_add_flag(h, LV_OBJ_FLAG_GESTURE_BUBBLE);
    ui_sheet_title(h);
    if (back) {   // back one level: chevron and title, one big target (ui_press, shared)
        lv_obj_t *l;
        ui_back_button(h, &inter_bold_28, 0xF2F2F2, text, list_page_cb, (void *)(intptr_t)0, &l);
        shadowed(l);
        return;
    }
    lv_obj_t *l = shadowed(label(h, &inter_bold_28, 0xF2F2F2, text));
    lv_obj_center(l);
}
static void caption(lv_obj_t *parent, const char *text)
{
    lv_obj_t *h = on_gradient(box(parent, 466, 36, 0, 0x000000));
    lv_obj_add_flag(h, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_t *l = shadowed(label(h, &inter_semibold_16, 0x8A8A8A, text));
    lv_obj_set_style_text_letter_space(l, 2, 0);
    lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, W_PAD + 4, -6);
}
static lv_obj_t *two_lines(lv_obj_t *r, int x, const char *name, const char *sub, int w)
{
    lv_obj_t *l = shadowed(label(r, &inter_regular_28, 0xECECEC, name));
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(l, sub ? LV_ALIGN_TOP_LEFT : LV_ALIGN_LEFT_MID, x, sub ? 8 : 0);
    // one line each: DOTS needs a set height, or the label wraps and grows
    // up over the title (9 Dec)
    lv_obj_set_height(l, lv_font_get_line_height(&inter_regular_28));
    if (sub) {
        lv_obj_t *s2 = label(r, &inter_semibold_16, 0x8A8A8A, sub);
        lv_obj_set_width(s2, w);
        lv_obj_set_height(s2, lv_font_get_line_height(&inter_semibold_16));
        lv_label_set_long_mode(s2, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(s2, LV_ALIGN_BOTTOM_LEFT, x, -8);
    }
    return l;
}
static void chevron(lv_obj_t *r)
{
    lv_obj_t *c = label(r, &lv_font_montserrat_22, 0x6A6A6A, LV_SYMBOL_RIGHT);
    lv_obj_align(c, LV_ALIGN_RIGHT_MID, -W_PAD, 0);
}
static void toggle_row(lv_obj_t *parent, const char *sym, const char *name, const char *sub, bool on, const char *key)
{
    lv_obj_t *r = row(parent, 72);
    lv_obj_t *ic = label(r, &lv_font_montserrat_28, W_ICON, sym);
    lv_obj_align(ic, LV_ALIGN_LEFT_MID, W_PAD, 0);
    two_lines(r, W_PAD + 46, name, sub, 300);
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 56, 32);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -W_PAD, 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x2E2E2E), 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x2E2E2E), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x9A9A9A), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x7A7A7A), LV_PART_KNOB);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0xF2F2F2), LV_PART_KNOB | LV_STATE_CHECKED);
    lv_obj_set_style_pad_all(sw, -3, LV_PART_KNOB);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, list_switch_cb, LV_EVENT_VALUE_CHANGED, (void *)key);
}
static void every_cycle_cb(lv_event_t *e)
{
    (void)e;
    int nx = s_d.every == 5 ? 15 : s_d.every == 15 ? 60 : 5;
    char js[32];
    snprintf(js, sizeof(js), "{\"every\": %d}", nx);
    s_d.every = nx;
    post_job(J_SETTINGS, NULL, js);
    list_fill();
}

// ---- the alert stack (11 Dec, from the approved mockup): rounded cards
// 14 px apart, newest first, each with a coloured icon for its kind (11 Dec).
// Tap one: it squeezes and springs back, then only that alert opens in Messages. Drag
// one sideways: it follows the finger over red with a bin; let go past half its width
// and it flies off, is cleared, and the cards below slide up; under half it springs back.
#define CARD_W   386   // x 40..426, the mockup's column
#define WC_W     434   // the Watching app's rows: x 16..450, clipped by the round glass
#define CARD_GAP UI_CARD_GAP   // the card library's gap (owner approved, 13 Dec; was 16)
#define AW_TILE_UP 20          // Watch-style alerts: the tile sticks out this far above each card (a margin on top of its slot)
#define COL_DEL  0xFF3B30
static struct { lv_obj_t *c; lv_point_t p0; int dx; bool h, v, in_pull; ui_drag_t g; } s_cd;
static char s_clear_id[24];
static bool s_card_busy;   // a card is under the finger or flying: no refill under it
static lv_obj_t *slot_of(lv_obj_t *c) { return lv_obj_get_parent(c); }
// The red with its bin (11 Dec): its own rounded pill in the gap the card
// leaves, 8 px short of the card, so no red corner ever shows past the card's curve;
// the bin sits at the side being uncovered (drag right: the left)
#define RV_GAP 8
static int reveal_w(int dx) { int w = LV_ABS(dx) - RV_GAP; return w < 0 ? 0 : w; }
static bool reveal_bin_left(int dx) { return dx > 0; }
static void slot_red(lv_obj_t *slot, bool on)   // shown only while it's dragged
{
    lv_obj_t *rv = lv_obj_get_child(slot, 0);
    if (!on) lv_obj_add_flag(rv, LV_OBJ_FLAG_HIDDEN);
}
static void reveal_set(lv_obj_t *slot, int dx)
{
    lv_obj_t *rv = lv_obj_get_child(slot, 0), *bin = lv_obj_get_child(rv, 0);
    int w = reveal_w(dx);
    if (w <= 0) { lv_obj_add_flag(rv, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_remove_flag(rv, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_size(rv, w, lv_obj_get_height(slot));   // the slot's height: a % of a content-sized parent is 0
    lv_obj_align(rv, reveal_bin_left(dx) ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_align(bin, reveal_bin_left(dx) ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, reveal_bin_left(dx) ? 24 : -24, 0);
    if (w < 64) lv_obj_add_flag(bin, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(bin, LV_OBJ_FLAG_HIDDEN);
}
// A card dragged sideways must be able to leave the screen whole (20 Dec, a photo: its edge cut in
// a straight line partway). LVGL clips an overflow-visible box's children to the box plus its extra draw size,
// and a slot's was the tile's 20 px: the card was cut 20 px past its column. While a card is off centre its slot
// draws the whole screen's width each side (LV_OBJ_FLAG_USER_1, aw_ext_cb); back at 0, the narrow size again.
#define SLOT_WIDE LV_OBJ_FLAG_USER_1
static void slot_wide(lv_obj_t *slot, bool wide)
{
    if (!slot || wide == lv_obj_has_flag(slot, SLOT_WIDE)) return;
    if (wide) lv_obj_add_flag(slot, SLOT_WIDE);
    else lv_obj_remove_flag(slot, SLOT_WIDE);
    lv_obj_refresh_ext_draw_size(slot);
}
static void card_x(void *o, int32_t v)
{
    slot_wide(slot_of(o), v != 0);
    lv_obj_set_style_translate_x(o, v, 0);   // follows the finger 1:1
    reveal_set(slot_of(o), v);               // the red fills the gap it leaves
}
static lv_obj_t *s_ac_all;         // "Clear all", in the list (NULL: not there); its fill makes it again
static void ac_other_show(void);   // "Clear other N"
static void slot_gone(lv_obj_t *slot)
{
    s_card_busy = false;
    lv_obj_delete_async(slot);
    if (s_d.n == 0) s_d.fresh = true;   // the last one: "You're all caught up"
    if (s_view == W_LIST && s_list_page == 3) ac_other_show();
}
static void card_gone(lv_anim_t *a)
{
    lv_obj_t *slot = slot_of(a->var);
    ui_meas_end("alerts card drag");   // (before its rows' glide, measured on its own)
    if (*s_clear_id) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        for (int i = 0; i < s_d.n; i++)
            if (!strcmp(s_d.items[i].id, s_clear_id)) {
                memmove(&s_d.items[i], &s_d.items[i + 1], (s_d.n - i - 1) * sizeof(witem_t));
                s_d.n--;
                if (s_d.count > 0) s_d.count--;
                break;
            }
        xSemaphoreGive(s_mu);
        ESP_LOGI(TAG, "alert %s swiped away: cleared", s_clear_id);
        if (may_mark(s_clear_id, "swiped away")) post_job(J_ACT, s_clear_id, "no");
        s_clear_id[0] = 0;
    }
    // the cards below slide up into its place
    // (laid out once, then only moved, on the shared curve; it used to shrink the slot and lay the list out every frame)
    lv_obj_t *list = lv_obj_get_parent(slot);
    ui_rows_mark(list);
    lv_obj_add_flag(slot, LV_OBJ_FLAG_HIDDEN);   // its red, its gap and the tile's room go at once
    if (s_ac_all && !aclear_all_pill(s_d.count, ac_on())) lv_obj_add_flag(s_ac_all, LV_OBJ_FLAG_HIDDEN);   // one left
    ui_rows_go(list, slot, UI_MOTION_GLIDE_MS, "alerts glide", slot_gone);
}
static void card_back(lv_anim_t *a) { s_card_busy = false; slot_red(slot_of(a->var), false); ui_meas_end("alerts card drag"); }
static void card_fly(lv_obj_t *c, int from, int to, bool gone)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, c);
    lv_anim_set_exec_cb(&a, card_x);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, gone ? 180 : 220);
    lv_anim_set_path_cb(&a, gone ? lv_anim_path_ease_in : lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, gone ? card_gone : card_back);
    lv_anim_start(&a);
}
// a tap squishes the card through ui_press: its drawn size, no scaled layer (13 Dec: the janky
// press, and the freeze when that layer couldn't be had)
static void card_squeeze(lv_obj_t *c, bool in) { ui_press_squeeze(c, in); }
static char s_open_after[24];
static void card_open_timer(lv_timer_t *t)
{
    lv_timer_delete(t);
    if (*s_open_after) { char id[24]; strlcpy(id, s_open_after, sizeof(id)); s_open_after[0] = 0; open_alert_messages(id); }
}
// A flick so quick the touch only saw where it started and where it let go has no PRESSING to mark
// it a scroll, so it came out as a tap: a second pull down that landed on a card as the list came in
// opened that alert in Messages (19 Dec).
// At the let-go: moved more than a tap, or pressed while the list was still being pulled or settling,
// it's not a tap.
// the list is being pulled in, springing open or shut (a swipe up closing it), or has just settled
static bool list_moving(void) { return s_pulling || gp_spring_running(&s_sw_y) || now_ms() < s_pull_quiet_until; }
bool watch_list_moving(void) { return list_moving() || s_sheet_drag || now_scroll_moving(); }
bool watch_now_up(void) { return s_list && s_list_page == P_NOW && lv_obj_get_child_count(s_list) > 0; }   // its page is made (it goes as it closes)
static void card_not_a_tap(lv_point_t p)
{
    int dx = p.x - s_cd.p0.x, dy = p.y - s_cd.p0.y;
    if (LV_ABS(dx) > 12 || LV_ABS(dy) > 12 || s_cd.in_pull) s_cd.v = true;
}

static void card_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *c = lv_event_get_current_target(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t p = {0, 0};
    if (in) lv_indev_get_point(in, &p);
    if (code == LV_EVENT_PRESSED) {
        s_cd.c = c;
        s_cd.p0 = p;
        s_cd.dx = 0;
        s_cd.h = s_cd.v = false;
        s_cd.in_pull = list_moving();   // the list still coming in, or going
        ui_drag_begin(&s_cd.g, p.x);
        s_card_busy = true;
        card_squeeze(c, true);
    } else if (code == LV_EVENT_PRESSING && s_cd.c == c) {
        int dx = ui_drag_move(&s_cd.g, p.x), dy = p.y - s_cd.p0.y;
        if (!s_cd.h && !s_cd.v) {
            if (LV_ABS(dx) > 12 && LV_ABS(dx) > LV_ABS(dy)) {
                s_cd.h = true;   // sideways: the card is ours, the list doesn't scroll under it
                ui_meas_begin("alerts card drag");   // to its fly away or back (tear meter, 27 Dec)
                lv_obj_remove_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
                ui_press_reset(c);
            } else if (LV_ABS(dy) > 12) {
                s_cd.v = true;   // a scroll of the list
                card_squeeze(c, false);
            }
        }
        if (s_cd.h) {
            s_cd.dx = dx;
            card_x(c, dx);   // follows the finger 1:1
        }
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && s_cd.c == c) {
        lv_obj_add_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
        if (!s_cd.h) card_not_a_tap(p);
        if (!s_cd.h) { card_squeeze(c, false); s_card_busy = false; return; }
        // past half the card, or a fling that would carry it there (ui_drag, as every screen)
        int go = ui_drag_release(&s_cd.g, p.x, CARD_W, 12);
        if (go) {
            strlcpy(s_clear_id, lv_obj_get_user_data(c) ? (const char *)lv_obj_get_user_data(c) : "", sizeof(s_clear_id));
            card_fly(c, s_cd.dx, go > 0 ? 520 : -520, true);
        } else card_fly(c, s_cd.dx, 0, false);
    } else if (code == LV_EVENT_CLICKED && s_cd.c == c && !s_cd.h && !s_cd.v) {
        const char *id = lv_obj_get_user_data(c);
        s_card_busy = false;
        if (id && *id && !*s_open_after) {   // it pops back first (~150 ms), then Messages opens
            strlcpy(s_open_after, id, sizeof(s_open_after));
            lv_timer_t *t = lv_timer_create(card_open_timer, 150, NULL);
            lv_timer_set_repeat_count(t, 1);
        }
    }
}
static void card_free_cb(lv_event_t *e) { free(lv_event_get_user_data(e)); }

// ---- Clear all's pills (29 Dec: both of them). "Clear all" is the list's last row; "Clear other N" rises over
// the grab bar after a swipe, only while the first isn't on the screen.
#define AC_PILL_FILL 0x242428
#define AC_OTHER_H 56
#define AC_OTHER_Y (UI_SHEET_GRAB_BOTTOM - 10 - AC_OTHER_H)
static lv_obj_t *s_ac_other, *s_ac_other_l;   // on the top layer, made on first use
static int64_t s_ac_other_until;              // 0: not up
static void ac_all_gone_cb(lv_event_t *e) { if (lv_event_get_target(e) == s_ac_all) s_ac_all = NULL; }
// A tap, and nothing else: not a swipe that began on it (it closes Alerts, or scrolls), not while the list is still
// being pulled in or settling. The Click only with a real tap, so not ui_press_add's.
static struct { lv_point_t p0; bool no; } s_ap;
static void ac_pill_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *o = lv_event_get_current_target(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t p = { 0, 0 };
    if (in) lv_indev_get_point(in, &p);
    if (code == LV_EVENT_PRESSED) {
        s_ap.p0 = p;
        s_ap.no = list_moving();
        ui_press_squeeze(o, true);
    } else if (code == LV_EVENT_PRESSING || code == LV_EVENT_CLICKED) {
        if (!s_ap.no && (LV_ABS(p.x - s_ap.p0.x) > 12 || LV_ABS(p.y - s_ap.p0.y) > 12)) { s_ap.no = true; ui_press_squeeze(o, false); }
        if (code != LV_EVENT_CLICKED || s_ap.no) return;
        ui_haptic_tap();
        lv_async_call((lv_async_cb_t)lv_event_get_user_data(e), (void *)(intptr_t)ui_fps_made_up());   // not inside its own event: the list is filled again
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) ui_press_squeeze(o, false);
}
static lv_obj_t *ac_pill(lv_obj_t *parent, int h, const lv_font_t *font, const char *text, lv_async_cb_t go)
{
    lv_obj_t *b = box(parent, LV_SIZE_CONTENT, h, LV_RADIUS_CIRCLE, AC_PILL_FILL);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(b, 22, 0);   // the cards' edge (AW_EDGE_OPA)
    lv_obj_set_style_pad_hor(b, 28, 0);
    lv_obj_set_style_transform_pivot_x(b, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(b, LV_PCT(50), 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_center(label(b, font, 0xFFFFFF, text));
    lv_obj_add_event_cb(b, ac_pill_cb, LV_EVENT_ALL, (void *)go);
    return b;
}
static bool ac_all_seen(void)
{
    if (!s_ac_all || lv_obj_has_flag(s_ac_all, LV_OBJ_FLAG_HIDDEN)) return false;
    lv_area_t a;
    lv_obj_get_coords(s_ac_all, &a);
    return a.y1 < 456 && a.y2 > 0;
}
static void ac_other_y(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static void ac_other_hidden(lv_anim_t *a) { lv_obj_add_flag(a->var, LV_OBJ_FLAG_HIDDEN); }
static void ac_other_move(int32_t from, int32_t to, bool gone)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_ac_other);
    lv_anim_set_exec_cb(&a, ac_other_y);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, gone ? 180 : 260);
    lv_anim_set_path_cb(&a, gone ? lv_anim_path_ease_in : lv_anim_path_ease_out);
    if (gone) lv_anim_set_completed_cb(&a, ac_other_hidden);
    lv_anim_start(&a);
}
static void ac_other_hide(void)   // at once: the other pill came in, or Alerts goes
{
    if (!s_ac_other || lv_obj_has_flag(s_ac_other, LV_OBJ_FLAG_HIDDEN)) return;
    lv_anim_delete(s_ac_other, ac_other_y);
    lv_obj_add_flag(s_ac_other, LV_OBJ_FLAG_HIDDEN);
    s_ac_other_until = 0;
}
static int s_ac_other_n;   // the number it says
static void ac_go(void *made_up);
static void ac_other_show(void)   // after a swipe, its rows settled
{
    int n = s_view == W_LIST && s_list_page == 3 ? aclear_other(s_d.count, ac_on(), ac_all_seen()) : 0;
    if (!n) { ac_other_hide(); return; }
    if (!s_ac_other) {
        s_ac_other = ac_pill(lv_layer_top(), AC_OTHER_H, &inter_semibold_22, "", ac_go);
        s_ac_other_l = lv_obj_get_child(s_ac_other, 0);
        lv_obj_set_style_bg_color(s_ac_other, lv_color_hex(0x111114), 0);   // darker than the cards it lies over, and a
        lv_obj_set_style_border_opa(s_ac_other, 69, 0);                     // clearer edge (27%): it was lost on them, 29 Dec
        lv_obj_align(s_ac_other, LV_ALIGN_TOP_MID, 0, AC_OTHER_Y);
        lv_obj_add_flag(s_ac_other, LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text_fmt(s_ac_other_l, "Clear other %d", s_ac_other_n = n);
    bool up = s_ac_other_until && !lv_obj_has_flag(s_ac_other, LV_OBJ_FLAG_HIDDEN);
    s_ac_other_until = now_ms() + ACLEAR_OTHER_MS;
    if (up) return;
    lv_obj_remove_flag(s_ac_other, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_ac_other);
    ac_other_move(466 - AC_OTHER_Y, 0, false);
}
static void ac_other_tick(void)
{
    if (!s_ac_other_until) return;
    if (ac_all_seen() || s_d.count < 2) { ac_other_hide(); return; }
    if (s_ac_other_n != s_d.count) lv_label_set_text_fmt(s_ac_other_l, "Clear other %d", s_ac_other_n = s_d.count);   // a new one, or one answered elsewhere
    if (now_ms() < s_ac_other_until) return;
    s_ac_other_until = 0;
    ac_other_move(0, 466 - AC_OTHER_Y, true);
}
static void ac_scroll_cb(lv_event_t *e) { (void)e; if (s_ac_other_until && ac_all_seen()) ac_other_hide(); }

static void list_fill(void);
static void rest_free(void);
static lv_timer_t *s_bake_t;
static void ac_landed(void *u)   // the last card is out: the Undo and its 6 s
{
    (void)u;
    ui_meas_end("alerts clear fly");
    s_card_busy = false;
    if (!ac_on() || s_view != W_LIST || s_list_page != 3) { s_list_stale = true; return; }   // closed meanwhile
    xSemaphoreTake(s_mu, portMAX_DELAY);
    aclear_shown(&s_ac, now_ms());
    xSemaphoreGive(s_mu);
    list_fill();
    lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);
}
static void ac_card_x(void *o, int32_t v) { slot_wide(slot_of(o), v != 0); lv_obj_set_style_translate_x(o, v, 0); }
static void ac_last_out(lv_anim_t *a) { (void)a; lv_async_call(ac_landed, NULL); }
static void ac_wait(lv_timer_t *t)
{
    if (s_card_busy && s_view == W_LIST) return;   // a swiped card still settling
    void *made_up = lv_timer_get_user_data(t);
    lv_timer_delete(t);
    ac_go(made_up);
}
static void ac_go(void *made_up)   // LVGL task: "Clear all" or "Clear other N"
{
    if (ac_on() || s_view != W_LIST || s_list_page != 3 || s_sheet_drag || s_d.count < 1) return;
    if (s_card_busy) { lv_timer_create(ac_wait, 30, made_up); return; }
    if (!ac_take(made_up || screen_pass_running())) { use_log("alerts clear: no room for its undo, nothing cleared"); return; }
    ac_other_hide();
    if (s_ac_all) lv_obj_add_flag(s_ac_all, LV_OBJ_FLAG_HIDDEN);
    rest_free();   // cards still to make: none of them will show
    if (s_bake_t) lv_timer_pause(s_bake_t);   // nor any words to picture
    s_card_busy = true;
    lv_obj_update_layout(s_list);
    lv_obj_t *card[8];
    int n = 0;
    for (uint32_t i = 0; i < lv_obj_get_child_count(s_list) && n < 8; i++) {
        lv_obj_t *slot = lv_obj_get_child(s_list, i), *c = lv_obj_get_child_count(slot) == 2 ? lv_obj_get_child(slot, 1) : NULL;
        lv_area_t a;
        if (!c || !lv_obj_get_user_data(c)) continue;
        lv_obj_get_coords(c, &a);
        if (a.y2 >= 0 && a.y1 - AW_TILE_UP < 466) card[n++] = c;
    }
    if (!n) { lv_async_call(ac_landed, NULL); return; }
    ui_meas_begin("alerts clear fly");
    for (int i = 0; i < n; i++) {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, card[i]);
        lv_anim_set_exec_cb(&a, ac_card_x);
        lv_anim_set_values(&a, 0, 520);
        lv_anim_set_duration(&a, ACLEAR_FLY_MS);
        lv_anim_set_delay(&a, i * ACLEAR_GAP_MS);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
        if (i == n - 1) lv_anim_set_completed_cb(&a, ac_last_out);
        lv_anim_start(&a);
    }
}
static void ac_undo(void *made_up) { (void)made_up; ac_end("undo", true); }   // watch_tick fills the list again
static void ac_line_w(void *o, int32_t v) { lv_obj_set_width(o, v); }
#define AC_LINE_W 160
static void ac_undo_rows(lv_obj_t *list)   // list_fill's, under "You're all caught up"
{
    lv_obj_t *b = ac_pill(list, 56, &inter_semibold_22, "Undo", ac_undo);
    lv_obj_set_style_margin_top(b, 6, 0);
    lv_obj_t *t = box(list, AC_LINE_W, 4, 2, 0xFFFFFF);
    lv_obj_set_style_bg_opa(t, LV_OPA_20, 0);
    lv_obj_set_style_margin_top(t, 24, 0);
    int left = (int)(s_ac.until - now_ms());
    if (left < 1) left = 1;
    lv_obj_t *l = box(t, AC_LINE_W, 4, 2, 0xFFFFFF);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, l);
    lv_anim_set_exec_cb(&a, ac_line_w);
    lv_anim_set_values(&a, AC_LINE_W * left / ACLEAR_UNDO_MS, 0);
    lv_anim_set_duration(&a, left);
    lv_anim_start(&a);
}
static void ac_all_row(lv_obj_t *list)   // list_fill's, under the last card
{
    if (!aclear_all_pill(s_d.count, ac_on())) return;
    s_ac_all = ac_pill(list, 44, &inter_semibold_20, "Clear all", ac_go);
    lv_obj_add_event_cb(s_ac_all, ac_all_gone_cb, LV_EVENT_DELETE, NULL);
}

// ---- the Watching app's rows (iOS redesign 10): each watch is a card from the shared library,
// with its source chip, title, latest result and a 46 px pause / play button; paused ones go
// grey and say "Paused". Swipe one left over red to delete it, with the alert cards' own
// drag code (card_x, card_fly: the card follows the finger, then flies off or springs back).
#define WC_BTN 46
static void list_fill_async(void *u) { (void)u; if (s_view == W_LIST) list_fill(); }   // (closed meanwhile: the next open fills it)
static int watch_index(const char *id)   // s_mu held
{
    for (int i = 0; i < s_d.nw; i++) if (!strcmp(s_d.watches[i].id, id)) return i;
    return -1;
}
static void wpause_cb(lv_event_t *e)   // the row's pause / play button, after its squish
{
    const char *id = lv_event_get_user_data(e);
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int i = id ? watch_index(id) : -1;
    xSemaphoreGive(s_mu);
    if (i < 0) return;
    s_sel = i;
    pause_cb(NULL);   // the same as the watch's own page: shown at once, the Mac told
}
static void wcard_delete(const char *id)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int i = watch_index(id);
    if (i >= 0) {
        memmove(&s_d.watches[i], &s_d.watches[i + 1], (s_d.nw - i - 1) * sizeof(wwatch_t));
        s_d.nw--;
    }
    xSemaphoreGive(s_mu);
    if (i < 0) return;
    s_d.fresh = true;   // laid out again once the rest have slid up
    ESP_LOGI(TAG, "watch %s: swiped away, deleted", id);
    post_job(J_ACT, id, "stop");
}
static void wcard_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *c = lv_event_get_current_target(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t p = {0, 0};
    if (in) lv_indev_get_point(in, &p);
    if (code == LV_EVENT_PRESSED) {
        s_cd.c = c;
        s_cd.p0 = p;
        s_cd.dx = 0;
        s_cd.h = s_cd.v = false;
        s_cd.in_pull = list_moving();   // the list still coming in, or going
        ui_drag_begin(&s_cd.g, p.x);
        s_card_busy = true;
        ui_press_squeeze(c, true);
    } else if (code == LV_EVENT_PRESSING && s_cd.c == c) {
        int dx = ui_drag_move(&s_cd.g, p.x), dy = p.y - s_cd.p0.y;
        if (!s_cd.h && !s_cd.v) {
            if (dx < -12 && -dx > LV_ABS(dy)) {
                s_cd.h = true;   // to the left: the card is ours, the list doesn't scroll under it
                ui_meas_begin("alerts card drag");   // (tear meter, 27 Dec)
                lv_obj_remove_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
                ui_press_reset(c);
            } else if (LV_ABS(dy) > 12 || LV_ABS(dx) > 12) {
                s_cd.v = true;   // a scroll of the list (or a swipe right: back)
                ui_press_squeeze(c, false);
            }
        }
        if (s_cd.h) {
            s_cd.dx = dx < 0 ? dx : 0;   // left only
            card_x(c, s_cd.dx);
        }
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && s_cd.c == c) {
        lv_obj_add_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
        if (!s_cd.h) card_not_a_tap(p);
        if (!s_cd.h) { ui_press_squeeze(c, false); s_card_busy = false; return; }
        int go = ui_drag_release(&s_cd.g, p.x, WC_W, 12);
        if (go < 0) {
            wcard_delete(lv_obj_get_user_data(c));
            s_clear_id[0] = 0;   // nothing for the alert code to clear: it only slides the rest up
            card_fly(c, s_cd.dx, -520, true);
        } else card_fly(c, s_cd.dx, 0, false);
    } else if (code == LV_EVENT_CLICKED && s_cd.c == c && !s_cd.h && !s_cd.v) {
        s_card_busy = false;
        xSemaphoreTake(s_mu, portMAX_DELAY);
        int i = watch_index(lv_obj_get_user_data(c));
        xSemaphoreGive(s_mu);
        if (i < 0) return;
        s_sel = i;   // its page, with what it looks for, Pause and Delete (as before)
        s_list_page = 2;
        ESP_LOGI(TAG, "watch page: %d", s_sel);
        lv_async_call(list_fill_async, NULL);   // not inside the card's own event
    }
}
static void aw_ext_cb(lv_event_t *e);
static void wcard(lv_obj_t *parent, const wwatch_t *w, int i)   // s_mu held
{
    (void)i;
    lv_obj_t *slot = box(parent, WC_W, LV_SIZE_CONTENT, 0, 0);   // the red with its bin, under the card
    lv_obj_set_style_bg_opa(slot, LV_OPA_TRANSP, 0);
    lv_obj_set_style_margin_bottom(slot, CARD_GAP, 0);
    lv_obj_add_flag(slot, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_add_event_cb(slot, aw_ext_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);   // a card dragged off: drawn whole (card_x)
    lv_obj_t *rv = box(slot, 0, 0, UI_CARD_RADIUS, COL_DEL);
    lv_obj_add_flag(rv, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_FLOATING);
    lv_obj_t *bin = label(rv, &lv_font_montserrat_28, 0xFFFFFF, LV_SYMBOL_TRASH);
    lv_obj_align(bin, LV_ALIGN_RIGHT_MID, -24, 0);
    lv_obj_t *c = ui_card_create(slot, WC_W);
    lv_obj_set_style_margin_bottom(c, 0, 0);   // the slot keeps the gap
    lv_obj_remove_flag(c, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);   // a sideways drag is the card's
    // the source chip: Watching's indigo with its eye (the Mac doesn't say a watch's source yet)
    lv_obj_t *chip = box(ui_card_lead(c), 34, 34, 9, 0x5E5CE6);
    lv_obj_set_style_bg_opa(chip, w->paused ? 115 : LV_OPA_COVER, 0);   // 45% when paused
    lv_obj_add_flag(chip, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_align(chip, LV_ALIGN_CENTER, 6, 0);
    lv_obj_t *eye = label(chip, &lv_font_montserrat_20, 0xFFFFFF, LV_SYMBOL_EYE_OPEN);
    lv_obj_center(eye);
    ui_card_set_main(c, w->title);
    ui_card_set_sub(c, w->paused ? "Paused" : (*w->status ? w->status : w->line));
    if (w->paused) lv_obj_set_style_text_color(ui_card_main_label(c), lv_color_hex(UI_CARD_SUB_COL), 0);
    ui_card_set_trail(c, WC_BTN + 18);
    lv_obj_t *b = box(c, WC_BTN, WC_BTN, LV_RADIUS_CIRCLE, 0x2C2C2E);   // pause / play
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, -18, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(b, 12);
    lv_obj_t *g = label(b, &lv_font_montserrat_20, 0xFFFFFF, w->paused ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    lv_obj_center(g);
    char *id = strdup(w->id), *id2 = strdup(w->id);
    lv_obj_set_user_data(c, id);
    lv_obj_add_event_cb(c, card_free_cb, LV_EVENT_DELETE, id);
    lv_obj_add_event_cb(c, wcard_cb, LV_EVENT_ALL, NULL);
    ui_press_add_then(b, wpause_cb, id2);
    lv_obj_add_event_cb(b, card_free_cb, LV_EVENT_DELETE, id2);
}

// The card as the approved mockup draws it (11 Dec, values 1:1 on the 466 px
// screen): a header row with a 22 px line icon in the kind's colour, the source and the
// time; under it the alert's words, Inter Regular 20, two lines at most.
#define AC_FILL   0x2C2C2E
#define AC_GREY   0xA8A8AD
#define AC_TEXT   0xF2F2F2
static uint32_t alert_colour(const char *type)
{
    if (!strcmp(type, "invite")) return 0xFF6B5E;
    if (!strcmp(type, "reply"))  return 0x4DA3FF;
    if (!strcmp(type, "todo"))   return 0x4CD97B;
    if (!strcmp(type, "watch"))  return 0xC08CFF;
    return 0xFFB340;   // a question
}
static lv_obj_t *ring(lv_obj_t *par, int w, int h, int r, uint32_t col)   // a 2 px outline
{
    lv_obj_t *o = box(par, w, h, r, col);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(col), 0);
    return o;
}
static lv_obj_t *stroke(lv_obj_t *par, const lv_point_precise_t *pts, int n, uint32_t col)
{
    lv_obj_t *l = lv_line_create(par);
    lv_line_set_points(l, pts, n);
    lv_obj_set_style_line_width(l, 2, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(col), 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_set_pos(l, 0, 0);
    return l;
}
static const lv_point_precise_t P_MAIL[] = { {3, 6}, {11, 12}, {19, 6} };
static const lv_point_precise_t P_TICK[] = { {6, 11}, {10, 15}, {16, 7} };
static const lv_point_precise_t P_HANDLE[] = { {14, 14}, {20, 20} };   // the magnifier's handle, off the lens
// Which picture an alert gets. A yes/no question that came from mail (the bridge's type
// "question", source Mail or a mailbox's name) is still mail: an envelope, in the question's
// colour (13 Dec).
// Only a question from somewhere else keeps the "?".
static const char *alert_icon_kind(const char *type, const char *source)
{
    if (!strcmp(type, "invite") || !strcmp(type, "reply") || !strcmp(type, "todo") || !strcmp(type, "watch")) return type;
    if (!*source || !strcasecmp(source, "mail") || !strcasecmp(source, "fastmail") || !strcasecmp(source, "gmail")) return "reply";
    return "question";
}
// the kind's line icon in col (white on the Watch-style tile; the tile has the kind's colour)
static lv_obj_t *alert_icon_in(lv_obj_t *parent, const char *type, const char *source, uint32_t col)
{
    type = alert_icon_kind(type, source);
    lv_obj_t *ic = box(parent, 22, 22, 0, 0);
    lv_obj_set_style_bg_opa(ic, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(ic, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    if (!strcmp(type, "invite")) {   // calendar: a page, its top rule and two rings
        lv_obj_t *pg = ring(ic, 20, 18, 4, col);
        lv_obj_set_pos(pg, 1, 3);
        lv_obj_t *rule = box(ic, 18, 2, 0, col);
        lv_obj_set_pos(rule, 2, 9);
        for (int k = 0; k < 2; k++) { lv_obj_t *t = box(ic, 2, 5, 1, col); lv_obj_set_pos(t, k ? 15 : 5, 0); }
    } else if (!strcmp(type, "reply")) {   // mail: an envelope and its flap
        lv_obj_t *env = ring(ic, 22, 16, 3, col);
        lv_obj_set_pos(env, 0, 3);
        stroke(ic, P_MAIL, 3, col);
    } else if (!strcmp(type, "todo")) {   // to-do: a circle with a tick
        ring(ic, 22, 22, LV_RADIUS_CIRCLE, col);
        stroke(ic, P_TICK, 3, col);
    } else if (!strcmp(type, "watch")) {   // watching: a magnifier, a lens and its handle
        // (13 Dec: the binoculars were unclear; the magnifier was picked)
        lv_obj_t *lens = ring(ic, 15, 15, LV_RADIUS_CIRCLE, col);
        lv_obj_set_pos(lens, 1, 1);
        lv_obj_t *h = stroke(ic, P_HANDLE, 2, col);
        lv_obj_set_style_line_width(h, 3, 0);
    } else {   // a question: a circle with ?
        ring(ic, 22, 22, LV_RADIUS_CIRCLE, col);
        lv_obj_t *q = label(ic, &inter_semibold_15, col, "?");
        lv_obj_center(q);
    }
    return ic;
}
// a camera alert: a video camera, a rounded body and its lens wedge, light blue (camera-card-v2.png)
// the card's age: "7:52 PM" today, "Yesterday", the weekday within a week, then "Dec 2"
// (ui_card_age); before the clock is set, "5 min ago"
static const char *alert_age(int age_min, int64_t at, char *buf, size_t n)
{
    time_t now = time(NULL);
    if (now < 1700000000) return age_text(age_min, buf, n);
    // the Mac's own time when it sent one: "N min ago" from the last check, taken from the clock
    // at draw time, showed a 12:26 alert as 12:27 (18 Dec)
    time_t t = at > 1700000000 ? (time_t)at : now - (time_t)age_min * 60;
    if (now - t < 60) return strlcpy(buf, "now", n), buf;   // the watch's "now" (18 Dec, watch-alerts.png)
    struct tm tw, tn;
    localtime_r(&t, &tw);
    localtime_r(&now, &tn);
    return ui_card_age(&tw, &tn, buf, n);
}
// The card, Apple Watch style (18 Dec, mockup watch-alerts.png): the
// kind's icon white on a coloured tile that sits over the card's top-left corner, the age ("now")
// grey at the top right, the title bold, the words under it; a see-through card with a hairline
// edge over the pal's gradient. No source line: the tile says what it is. A camera alert keeps
// its 72 px still, on the right beside the words.
#define AW_TILE      44    // the tile, px square
#define AW_TILE_R    12
#define AW_TILE_X    (-8)  // and left of it
// the card library's fill: the Mac bakes the camera stills' corners in it (puffs_cameras CARD_RGB),
// so the 72 px still needs no clipping (a clip_corner layer on every drag frame)
#define AW_FILL      UI_CARD_FILL
#define AW_FILL_OPA  LV_OPA_COVER   // was UI_CARD_OPA (94%): the 6% of gradient behind a card was a per-pixel blend of
                                    // every card in every scroll frame; opaque it is a plain fill (20 Dec, Alerts scroll at 17 fps)
#define AW_EDGE_OPA  22    // the 1 px white edge
#define AW_PAD_X     20
#define AW_PAD_TOP   10
#define AW_PAD_BOT   16
#define AW_AGE_COL   0x9A9AA0
#define AW_BODY_COL  0xEBEBF0
#define AW_TITLE_MAX 2     // lines
#define AW_BODY_MAX  3
static int aw_lines(const lv_font_t *f, const char *t, int w)   // the lines t takes in w px (aw_text; alert_card_h)
{
    lv_point_t sz;
    lv_text_get_size(&sz, t, f, 0, 0, w, LV_TEXT_FLAG_NONE);
    int lh = lv_font_get_line_height(f);
    return LV_MAX(1, (sz.y + lh / 2) / lh);
}
// a label of at most max lines in w px, "..." past that (sized here: LVGL dots need a fixed height)
static lv_obj_t *aw_text(lv_obj_t *parent, const lv_font_t *f, uint32_t col, const char *t, int w, int max)
{
    lv_obj_t *l = label(parent, f, col, t);
    lv_obj_set_width(l, w);
    int lh = lv_font_get_line_height(f), lines = aw_lines(f, t, w);
    lv_label_set_long_mode(l, lines > max ? LV_LABEL_LONG_MODE_DOTS : LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(l, LV_MIN(lines, max) * lh);
    lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    return l;
}
// The tile reaches AW_TILE_UP above the card and -AW_TILE_X left of it. LVGL clips a box's children
// to its area plus its draw margin, OVERFLOW_VISIBLE or not (lv_refr.c lv_obj_redraw), and ui_cache
// pictures the same area, so EVERY box from the tile up to the list needs that margin: the card
// (18 Dec) and its slot, which still cut the top off (photo, 19 Dec).
#define AW_OVERHANG LV_MAX(AW_TILE_UP, -(AW_TILE_X))
_Static_assert(AW_OVERHANG == WATCH_ALERT_CARD_OVERHANG, "watch.h's overhang for other callers");
static void aw_ext_cb(lv_event_t *e)   // a card or its slot: the tile's overhang; a slot with its card off centre: the screen
{
    lv_event_set_ext_draw_size(e, lv_obj_has_flag(lv_event_get_current_target(e), SLOT_WIDE) ? 466 : AW_OVERHANG);
}
// The Alerts scroll's draw split (screen passes only, never real use: GF's builds have no test hooks, so a hooks-only split never ran; GF 20 Dec: the scroll is draw-bound, ~43 ms a frame): while
// the list scrolls, each frame's drawing is timed by part, from the objects' own draw events (one software draw
// unit, no OS: a draw task runs as it is made, so begin..end is its drawing). The gradient; each card's own fill
// and edge (its MAIN); what is drawn in it after that (its text: row pictures or live labels, the tile); the
// rest of the frame (the top layer, home's screen, the list's own). One line per scroll in battery.log.
#include "src/draw/lv_draw_private.h"
#include "src/draw/sw/lv_draw_sw.h"
#include "src/misc/lv_area_private.h"
static bool s_split_on;
static int64_t s_sp_t[4], s_sp_frame0, s_sp_frames_us, s_sp_grad0, s_sp_card0, s_sp_in0;
static int s_sp_frames;
static void split_obj_cb(lv_event_t *e)
{
    if (!s_split_on) return;
    lv_event_code_t code = lv_event_get_code(e);
    int64_t now = esp_timer_get_time();
    bool grad = lv_event_get_user_data(e) == NULL;
    if (grad) {
        if (code == LV_EVENT_DRAW_MAIN_BEGIN) s_sp_grad0 = now;
        else if (code == LV_EVENT_DRAW_MAIN_END && s_sp_grad0) { s_sp_t[0] += now - s_sp_grad0; s_sp_grad0 = 0; }
        return;
    }
    if (code == LV_EVENT_DRAW_MAIN_BEGIN) s_sp_card0 = now;
    else if (code == LV_EVENT_DRAW_MAIN_END && s_sp_card0) { s_sp_t[1] += now - s_sp_card0; s_sp_card0 = 0; s_sp_in0 = now; }
    else if (code == LV_EVENT_DRAW_POST_END && s_sp_in0) { s_sp_t[2] += now - s_sp_in0; s_sp_in0 = 0; }
}
// lv_refr's own phases, for the "rest" (GF 20 Dec: ~12 ms a frame even on the close slide, where little draws):
// before rendering (layouts, joining the dirty areas: REFR_START..RENDER_START), the flush calls (the byte swap,
// the turned copy, handing the strip to the panel), waiting for the panel, and after rendering. What is left of
// RENDER_START..RENDER_READY is walking the objects and drawing, strip by strip. One line, a drain after the others.
enum { PH_BEFORE, PH_FLUSH, PH_WAIT, PH_AFTER, PH_N };
static int64_t s_ph_us[PH_N], s_ph_at[PH_N], s_ph_render_us, s_ph_due;
static uint32_t s_ph_strips;
static void split_disp_cb(lv_event_t *e)
{
    if (!s_split_on) return;
    lv_event_code_t code = lv_event_get_code(e);
    int64_t now = esp_timer_get_time();
    switch (code) {
    case LV_EVENT_REFR_START: s_sp_frame0 = now; s_ph_at[PH_BEFORE] = now; s_ph_at[PH_AFTER] = 0; return;
    case LV_EVENT_RENDER_START:
        if (s_ph_at[PH_BEFORE]) { s_ph_us[PH_BEFORE] += now - s_ph_at[PH_BEFORE]; s_ph_at[PH_BEFORE] = 0; }
        s_ph_render_us -= now;
        return;
    case LV_EVENT_RENDER_READY: s_ph_render_us += now; s_ph_at[PH_AFTER] = now; return;
    case LV_EVENT_FLUSH_START: s_ph_at[PH_FLUSH] = now; return;
    case LV_EVENT_FLUSH_FINISH:
        if (s_ph_at[PH_FLUSH]) { s_ph_us[PH_FLUSH] += now - s_ph_at[PH_FLUSH]; s_ph_at[PH_FLUSH] = 0; s_ph_strips++; }
        return;
    case LV_EVENT_FLUSH_WAIT_START: s_ph_at[PH_WAIT] = now; return;
    case LV_EVENT_FLUSH_WAIT_FINISH:
        if (s_ph_at[PH_WAIT]) { s_ph_us[PH_WAIT] += now - s_ph_at[PH_WAIT]; s_ph_at[PH_WAIT] = 0; }
        return;
    default: break;   // LV_EVENT_REFR_READY
    }
    if (s_ph_at[PH_AFTER]) { s_ph_us[PH_AFTER] += now - s_ph_at[PH_AFTER]; s_ph_at[PH_AFTER] = 0; }
    if (s_sp_frame0) { s_sp_frames_us += now - s_sp_frame0; s_sp_frames++; s_sp_frame0 = 0; }
}
static void split_watch(lv_obj_t *o, bool card)
{
    static const lv_event_code_t codes[] = { LV_EVENT_DRAW_MAIN_BEGIN, LV_EVENT_DRAW_MAIN_END, LV_EVENT_DRAW_POST_END };
    for (int i = 0; i < 3; i++) lv_obj_add_event_cb(o, split_obj_cb, codes[i], card ? (void *)1 : NULL);
}
// Pixel time by draw-task type (GF 20 Dec: LVGL runs a separate draw thread here, so the objects' draw events
// time making the tasks, not drawing them). While the split is on, a draw unit of this file takes the plain
// software tasks (fills, borders, shadows, text, images LVGL's own unit would take) and runs LVGL's own
// software drawing for each in the LVGL task, timed: µs, tasks and pixels summed per type, images split by
// opaque (RGB565, full opacity) and blended. Off the scroll it takes nothing. Row pictures stay ui_cache's.
enum { DT_FILL, DT_BORDER, DT_SHADOW, DT_TEXT, DT_IMG_OPAQUE, DT_IMG_BLEND, DT_N };
static int64_t s_dt_us[DT_N];
static uint32_t s_dt_n[DT_N], s_dt_px[DT_N], s_dt_left;   // left: tasks other units drew (row pictures, layers)
static lv_draw_unit_t *s_dt_unit;

static int dt_kind(const lv_draw_task_t *t)
{
    switch (t->type) {
    case LV_DRAW_TASK_TYPE_FILL: return DT_FILL;
    case LV_DRAW_TASK_TYPE_BORDER: return DT_BORDER;
    case LV_DRAW_TASK_TYPE_BOX_SHADOW: return DT_SHADOW;
    case LV_DRAW_TASK_TYPE_LABEL:
    case LV_DRAW_TASK_TYPE_LETTER: return DT_TEXT;
    case LV_DRAW_TASK_TYPE_IMAGE: {
        const lv_draw_image_dsc_t *d = t->draw_dsc;
        if (d->skew_x || d->skew_y || d->bitmap_mask_src || d->header.cf >= LV_COLOR_FORMAT_PROPRIETARY_START) return -1;
        bool opaque = d->header.cf == LV_COLOR_FORMAT_RGB565 && d->opa >= LV_OPA_MAX && d->recolor_opa <= LV_OPA_MIN
                      && d->rotation == 0 && d->scale_x == LV_SCALE_NONE && d->scale_y == LV_SCALE_NONE && d->clip_radius == 0;
        return opaque ? DT_IMG_OPAQUE : DT_IMG_BLEND;
    }
    default: return -1;
    }
}
static int32_t dt_evaluate(lv_draw_unit_t *u, lv_draw_task_t *t)
{
    if (!s_split_on) return 0;
    if (dt_kind(t) < 0 || t->preference_score == 0) { s_dt_left++; return 0; }   // 0: ui_cache's row picture
    t->preferred_draw_unit_id = (uint8_t)u->idx;
    t->preference_score = 1;
    return 0;
}
static void dt_run(lv_draw_task_t *t, int k)
{
    lv_area_t c;
    if (lv_area_intersect(&c, &t->area, &t->clip_area)) s_dt_px[k] += lv_area_get_size(&c);
    int64_t t0 = esp_timer_get_time();
    switch (t->type) {
    case LV_DRAW_TASK_TYPE_FILL: lv_draw_sw_fill(t, t->draw_dsc, &t->area); break;
    case LV_DRAW_TASK_TYPE_BORDER: lv_draw_sw_border(t, t->draw_dsc, &t->area); break;
    case LV_DRAW_TASK_TYPE_BOX_SHADOW: lv_draw_sw_box_shadow(t, t->draw_dsc, &t->area); break;
    case LV_DRAW_TASK_TYPE_LABEL: lv_draw_sw_label(t, t->draw_dsc, &t->area); break;
    case LV_DRAW_TASK_TYPE_LETTER: lv_draw_sw_letter(t, t->draw_dsc, &t->area); break;
    case LV_DRAW_TASK_TYPE_IMAGE: lv_draw_sw_image(t, t->draw_dsc, &t->area); break;
    default: break;
    }
    s_dt_us[k] += esp_timer_get_time() - t0;
    s_dt_n[k]++;
}
static int32_t dt_dispatch(lv_draw_unit_t *u, lv_layer_t *layer)
{
    int32_t n = 0;
    lv_draw_task_t *t = NULL;
    while ((t = lv_draw_get_next_available_task(layer, t, (uint8_t)u->idx))) {
        int k = dt_kind(t);
        if (k < 0) continue;
        t->state = LV_DRAW_TASK_STATE_IN_PROGRESS;
        t->draw_unit = u;
        dt_run(t, k);
        t->state = LV_DRAW_TASK_STATE_FINISHED;
        n++;
    }
    if (!n) return LV_DRAW_UNIT_IDLE;
    lv_draw_dispatch_request();
    return n;
}

// Robust to how a scroll ends (GF 20 Dec: no line came from SCROLL_BEGIN/END: the shared rubber band sends
// SCROLL_BEGIN again for its scroll back, and a throw's end may never reach the list): a scroll is every frame
// while the list's position keeps changing (LV_EVENT_SCROLL), and its lines go out once it has been still for
// SPLIT_QUIET_MS, or when Alerts closes. Two lines, each under use_log's 111 characters.
#define SPLIT_QUIET_MS 300
static int64_t s_sp_moved;
static void split_reset(void)
{
    memset(s_sp_t, 0, sizeof(s_sp_t));
    s_sp_frames_us = 0;
    s_sp_frames = 0;
    s_sp_frame0 = s_sp_grad0 = s_sp_card0 = s_sp_in0 = 0;
    memset(s_dt_us, 0, sizeof(s_dt_us));
    memset(s_dt_n, 0, sizeof(s_dt_n));
    memset(s_dt_px, 0, sizeof(s_dt_px));
    s_dt_left = 0;
    memset(s_ph_us, 0, sizeof(s_ph_us));
    memset(s_ph_at, 0, sizeof(s_ph_at));
    s_ph_render_us = 0;
    s_ph_strips = 0;
}
static void split_emit(void)   // LVGL task: the scroll so far, out to battery.log, and off
{
    if (!s_split_on) return;
    s_split_on = false;
    if (s_sp_frames < 3) return;
    float n = (float)s_sp_frames, fr = s_sp_frames_us / 1000.0f / n;
    float g = s_sp_t[0] / 1000.0f / n, cf = s_sp_t[1] / 1000.0f / n, ci = s_sp_t[2] / 1000.0f / n;
    use_log("as split %d fr, render %.1f ms/fr: grad %.1f, card fill %.1f, content %.1f, rest %.1f",
            s_sp_frames, fr, g, cf, ci, fr - g - cf - ci);
    float m[DT_N];
    unsigned long kpx[DT_N];
    for (int k = 0; k < DT_N; k++) { m[k] = s_dt_us[k] / 1000.0f / n; kpx[k] = (unsigned long)(s_dt_px[k] / s_sp_frames / 1000); }
    use_log("as px ms fill %.1f bord %.1f shad %.1f text %.1f imgO %.1f imgB %.1f|kpx %lu %lu %lu %lu %lu %lu|oth %lu",
            m[DT_FILL], m[DT_BORDER], m[DT_SHADOW], m[DT_TEXT], m[DT_IMG_OPAQUE], m[DT_IMG_BLEND],
            kpx[DT_FILL], kpx[DT_BORDER], kpx[DT_SHADOW], kpx[DT_TEXT], kpx[DT_IMG_OPAQUE], kpx[DT_IMG_BLEND],
            (unsigned long)(s_dt_left / s_sp_frames));
    s_ph_due = esp_timer_get_time() + 2300000;   // the refresh phases: after the next drain (use_log holds 4)
}
static void split_phases_emit(void)
{
    s_ph_due = 0;
    if (s_sp_frames < 3) return;
    float n = (float)s_sp_frames;
    float walk = (s_ph_render_us - s_ph_us[PH_FLUSH] - s_ph_us[PH_WAIT]) / 1000.0f / n;
    use_log("as refr ms/fr: before %.1f, walk+draw %.1f, flush %.1f (%lu strips), panel wait %.1f, after %.1f",
            s_ph_us[PH_BEFORE] / 1000.0f / n, walk, s_ph_us[PH_FLUSH] / 1000.0f / n,
            (unsigned long)(s_ph_strips / s_sp_frames), s_ph_us[PH_WAIT] / 1000.0f / n, s_ph_us[PH_AFTER] / 1000.0f / n);
}
static void split_quiet_cb(lv_timer_t *t)
{
    (void)t;
    if (s_split_on && esp_timer_get_time() - s_sp_moved > SPLIT_QUIET_MS * 1000LL) split_emit();
    if (s_ph_due && !s_split_on && esp_timer_get_time() > s_ph_due) split_phases_emit();
}
static void split_scroll_cb(lv_event_t *e)   // LV_EVENT_SCROLL: the list moved (a drag, a throw, the rubber band)
{
    (void)e;
    static bool hooked;
    if (!screen_pass_running()) return;   // only in a screen pass: real use never pays for it
    if (!hooked) {
        s_dt_unit = lv_draw_create_unit(sizeof(lv_draw_unit_t));
        s_dt_unit->name = "SPLIT";
        s_dt_unit->evaluate_cb = dt_evaluate;
        s_dt_unit->dispatch_cb = dt_dispatch;
        lv_display_t *d = lv_display_get_default();
        lv_display_add_event_cb(d, split_disp_cb, LV_EVENT_REFR_START, NULL);
        static const lv_event_code_t ph[] = { LV_EVENT_REFR_READY, LV_EVENT_RENDER_START, LV_EVENT_RENDER_READY,
                                              LV_EVENT_FLUSH_START, LV_EVENT_FLUSH_FINISH, LV_EVENT_FLUSH_WAIT_START,
                                              LV_EVENT_FLUSH_WAIT_FINISH };
        for (int i = 0; i < (int)(sizeof(ph) / sizeof(ph[0])); i++) lv_display_add_event_cb(d, split_disp_cb, ph[i], NULL);
        lv_timer_create(split_quiet_cb, 100, NULL);
        hooked = true;
    }
    s_sp_moved = esp_timer_get_time();
    if (!s_split_on) { if (s_ph_due) split_phases_emit(); split_reset(); s_split_on = true; }
}

// The words of an alert's card: the title over the question, or (false) the question alone
static bool card_two(const witem_t *w, const char **title)
{
    *title = w->title;
    if (!strncmp(*title, "[TEST] ", 7)) *title += 7;
    return **title && strcmp(*title, w->question);
}
#define AW_TEXT_W (CARD_W - 2 * AW_PAD_X)
// How tall alert_card_in makes w's card, without making it (test_alerts_first_screen.py holds the two together)
static int alert_card_h(const witem_t *w)   // s_mu held
{
    const char *title;
    int tw = AW_TEXT_W, big = lv_font_get_line_height(&inter_semibold_24), h;
    if (card_two(w, &title)) h = LV_MIN(aw_lines(&inter_semibold_24, title, tw), AW_TITLE_MAX) * big
                                 + LV_MIN(aw_lines(&inter_regular_23, w->question, tw), AW_BODY_MAX) * lv_font_get_line_height(&inter_regular_23);
    else h = LV_MIN(aw_lines(&inter_semibold_24, w->question, tw), AW_TITLE_MAX + 1) * big;
    return 1 + AW_PAD_TOP + lv_font_get_line_height(&inter_semibold_17) + h + AW_PAD_BOT + 1;   // 1: its edge
}
static lv_obj_t *alert_slot(lv_obj_t *parent)
{
    // the slot: red with a bin at each end, seen only where the card has been dragged off
    lv_obj_t *slot = box(parent, CARD_W, LV_SIZE_CONTENT, 0, 0);
    lv_obj_set_style_bg_opa(slot, LV_OPA_TRANSP, 0);
    lv_obj_set_style_margin_bottom(slot, CARD_GAP, 0);
    lv_obj_set_style_margin_top(slot, AW_TILE_UP, 0);   // room for the tile over the card's corner
    lv_obj_add_flag(slot, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(slot, LV_OBJ_FLAG_OVERFLOW_VISIBLE);   // the card slides out past it, not cut at its edge
    lv_obj_add_event_cb(slot, aw_ext_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);   // and the tile isn't cut at its top
    lv_obj_refresh_ext_draw_size(slot);
    return slot;
}
static void alert_card_in(lv_obj_t *slot, const witem_t *w)   // s_mu held
{
    char a[32], age_s[24];
    lv_obj_t *rv = box(slot, 0, 0, UI_CARD_RADIUS, COL_DEL);   // the red pill (reveal_set), first: under the card
    lv_obj_add_flag(rv, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_FLOATING);
    lv_obj_t *bin = label(rv, &lv_font_montserrat_28, 0xFFFFFF, LV_SYMBOL_TRASH);
    lv_obj_align(bin, LV_ALIGN_LEFT_MID, 24, 0);
    // the card: a column, content-tall
    lv_obj_t *c = box(slot, CARD_W, LV_SIZE_CONTENT, UI_CARD_RADIUS + 2, AW_FILL);
    lv_obj_set_style_bg_opa(c, AW_FILL_OPA, 0);
    if (screen_pass_running()) split_watch(c, true);   // the scroll split (a pass only)
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(c, AW_EDGE_OPA, 0);
    lv_obj_set_style_pad_left(c, AW_PAD_X, 0);
    lv_obj_set_style_pad_right(c, AW_PAD_X, 0);
    lv_obj_set_style_pad_top(c, AW_PAD_TOP, 0);
    lv_obj_set_style_pad_bottom(c, AW_PAD_BOT, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_OVERFLOW_VISIBLE);   // the tile sticks out
    lv_obj_remove_flag(c, LV_OBJ_FLAG_GESTURE_BUBBLE);   // a sideways drag is the card's, not "close"
    lv_obj_remove_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_transform_pivot_x(c, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(c, LV_PCT(50), 0);
    // the age, right; the TEST tag (11 Dec) beside it
    snprintf(a, sizeof(a), "%s%s", alert_age(w->age, w->at, age_s, sizeof(age_s)), is_test_alert(w->id) ? " \xc2\xb7 TEST" : "");
    lv_obj_t *age = label(c, &inter_semibold_17, AW_AGE_COL, a);
    lv_obj_set_width(age, CARD_W - 2 * AW_PAD_X);
    lv_obj_set_style_text_align(age, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_add_flag(age, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    // the words: the title bold, the question under it; no title: the question alone, bold
    const int tw = AW_TEXT_W;
    const char *title;
    if (card_two(w, &title)) {
        aw_text(c, &inter_semibold_24, 0xFFFFFF, title, tw, AW_TITLE_MAX);
        lv_obj_set_style_margin_bottom(aw_text(c, &inter_regular_23, AW_BODY_COL, w->question, tw, AW_BODY_MAX), 0, 0);
    } else {
        aw_text(c, &inter_semibold_24, 0xFFFFFF, w->question, tw, AW_TITLE_MAX + 1);
    }
    // the tile last, so it draws over the card's corner; floating: out of the column
    lv_obj_t *tile = box(c, AW_TILE, AW_TILE, AW_TILE_R, alert_colour(w->type));
    lv_obj_add_flag(tile, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_pos(tile, AW_TILE_X - AW_PAD_X, -AW_TILE_UP - AW_PAD_TOP);
    lv_obj_t *ic = alert_icon_in(tile, w->type, w->source, 0xFFFFFF);
    lv_obj_center(ic);
    lv_obj_add_flag(ic, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    char *id = strdup(w->id);
    lv_obj_set_user_data(c, id);
    lv_obj_add_event_cb(c, card_free_cb, LV_EVENT_DELETE, id);
    lv_obj_add_event_cb(c, card_cb, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(c, aw_ext_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    lv_obj_refresh_ext_draw_size(c);
}

// A pull spent ~200 ms making all 12 cards before anything moved (28 Dec; nothing is made ahead since 27 Dec). Now a
// fill makes the cards the first screen shows; each one below is its empty slot, already as tall as its card, so the
// list's length, the bar and the swipe up from its end are right at once. Those cards are made one a step once Alerts
// is still (bake_step_cb), and any that is about to show is made before that frame is drawn (rest_refr_cb: a scroll,
// or cards gliding up into a cleared one's place), so an empty slot is never seen. They are made from copies of the
// alerts as they were at the fill, as the first ones were; a new alert fills the list again, as always. A close with
// cards still to make gives it all back (rest_drop) and the next open fills again.
#define AW_REST_STEP_MS 20
#define AW_REST_AHEAD   160   // px past the screen, while it scrolls: made on a frame that needed none
static witem_t *s_rest;       // the copies (PSRAM), NULL: every card is made
static lv_obj_t *s_rest_slot[MAX_ITEMS];   // s_rest[i]'s empty slot; NULL once its card is in
static int s_rest_n, s_rest_all, s_rest_seen;   // still to make; at the fill; made for a frame about to show them
static int32_t s_rest_sy;
static int64_t s_rest_us, s_rest_t0;
static lv_timer_t *s_bake_t;   // the step baker (bake_step_cb)
static size_t s_bake_bytes;
static uint32_t s_bake_reused, s_bake_made;
static void bake_in(lv_obj_t *o, lv_color_t under, int *made, bool reuse_only);
static void rest_free(void)
{
    if (s_rest) heap_caps_free(s_rest);
    s_rest = NULL;
    memset(s_rest_slot, 0, sizeof(s_rest_slot));
    s_rest_n = 0;
}
static void rest_make(int i, bool seen)   // LVGL task, lock held
{
    lv_obj_t *slot = s_rest_slot[i];
    if (!s_rest || !slot) return;
    int64_t t0 = esp_timer_get_time();
    s_rest_slot[i] = NULL;
    alert_card_in(slot, &s_rest[i]);
    lv_obj_set_height(slot, LV_SIZE_CONTENT);
    if (s_bake_bytes) {   // words pictured before this fill: shown at once (cards_bake)
        int got = 0;
        lv_obj_t *c = lv_obj_get_child(slot, 1);
        lv_obj_update_layout(s_list);
        bake_in(c, lv_obj_get_style_bg_color(c, 0), &got, true);
        s_bake_reused += got;
        s_bake_made += got;
    }
    s_rest_us += esp_timer_get_time() - t0;
    s_rest_seen += seen;
    if (--s_rest_n) return;
    use_log("alerts rest made: %d cards in %d ms, %d of them as they came into view, all %d ms after the list", s_rest_all,
            (int)(s_rest_us / 1000), s_rest_seen, (int)((esp_timer_get_time() - s_rest_t0) / 1000));
    rest_free();
}
static void rest_step(void)   // the next one down
{
    for (int i = 0; i < s_rest_all; i++) if (s_rest_slot[i]) { rest_make(i, false); return; }
}
static void rest_show(void)   // LVGL task, lock held: before a frame, the cards it shows
{
    if (!s_rest_n || !s_list || lv_obj_has_flag(s_list, LV_OBJ_FLAG_HIDDEN)) return;   // hidden: its picture shows
    lv_obj_update_layout(s_list);
    lv_area_t l, a;
    lv_obj_get_coords(s_list, &l);
    int32_t sy = lv_obj_get_scroll_y(s_list);
    bool moved = sy != s_rest_sy, made = false;
    s_rest_sy = sy;
    int ahead = -1;
    for (int i = 0; i < s_rest_all; i++) {
        if (!s_rest_slot[i]) continue;
        lv_obj_get_coords(s_rest_slot[i], &a);
        if (a.y1 - AW_OVERHANG <= l.y2 && a.y2 >= l.y1) { rest_make(i, true); made = true; if (!s_rest) return; }
        else if (ahead < 0 && a.y1 - AW_OVERHANG <= l.y2 + AW_REST_AHEAD && a.y2 >= l.y1 - AW_REST_AHEAD) ahead = i;
    }
    if (moved && !made && ahead >= 0) rest_make(ahead, true);
}
static void rest_refr_cb(lv_event_t *e) { (void)e; rest_show(); }   // the display's LV_EVENT_REFR_START
static void rest_clean(void *u)   // after the close, not inside a card's own event
{
    (void)u;
    if (!s_list || s_filled_page != -1 || s_view != W_NONE) return;   // filled again meanwhile
    lv_obj_clean(s_list);
    s_cd.c = NULL;
    s_card_busy = false;
}
static void rest_drop(void)   // a close, or a kept picture let go, with cards still to make
{
    if (!s_rest_n) return;
    rest_free();
    s_filled_page = -1;   // the next open fills it
    lv_async_call(rest_clean, NULL);
}
static void alert_cards(lv_obj_t *list)   // list_fill's, s_mu held: the first screen's cards, and a slot for each below it
{
    int y = UI_SHEET_TOP + 64;   // under the title
    for (int i = 0, k = -1; i < s_d.n; i++) {
        lv_obj_t *slot = alert_slot(list);
        int h = alert_card_h(&s_d.items[i]);
        if (k < 0 && y + AW_TILE_UP - AW_OVERHANG >= 466 && (s_rest = heap_caps_malloc((s_d.n - i) * sizeof(witem_t), MALLOC_CAP_SPIRAM))) {
            k = i;
            memcpy(s_rest, &s_d.items[i], (s_d.n - i) * sizeof(witem_t));
            s_rest_n = s_rest_all = s_d.n - i;
            s_rest_seen = 0;
            s_rest_us = 0;
            s_rest_sy = 0;
            s_rest_t0 = esp_timer_get_time();
        }
        if (k < 0) alert_card_in(slot, &s_d.items[i]);   // (no room for the copies: every card now)
        else { lv_obj_set_height(slot, h); s_rest_slot[i - k] = slot; }
        y += AW_TILE_UP + h + CARD_GAP;
    }
}

// Each card's words drawn once (GF 20 Dec, the scroll split: text was 7.9 ms of a 30 ms frame, every label drawn
// glyph by glyph each frame; ui_cache's row pictures are off in shipped builds). The cards are a solid fill now,
// so each label's words are drawn once onto that fill into an opaque RGB565 picture in PSRAM, the picture shown
// as the label's child and the label's own text made see-through: a scrolling card's words are one plain copy.
// Labels never change in place here (the list is filled again for any change), so once per fill is enough.
// Only as tight as the words (a short age is a small picture); within AW_BAKE_MAX in all (ui_cache's budget, unused
// while its row pictures are off), and never so PSRAM can't hold the pull's one picture (AW_BAKE_KEEP_BLOCK) or
// the rest (AW_BAKE_KEEP_FREE): past either, the words stay live.
#define AW_BAKE_MAX        (600 * 1024)
#define AW_BAKE_KEEP_BLOCK (466 * 466 * 2 + 64 * 1024)
#define AW_BAKE_KEEP_FREE  (1200 * 1024)
#define AW_BAKE_N 48
// The pictures are kept by what they show (GF 20 Dec): the words, their font, colour and alignment, the card's
// colour under them, and the picture's size. A list filled again while open or made ahead shows each unchanged
// label's picture at once, never baked twice; only new words are baked (in steps). Pictures no label shows after
// a fill's steps are freed; all of them on a close or a dropped warm (cards_unbake), as before.
typedef struct { uint32_t key; uint32_t gen; lv_image_dsc_t d; } bake_pic_t;   // d.data NULL: free
static EXT_RAM_BSS_ATTR bake_pic_t s_pic[AW_BAKE_N];
static uint32_t s_bake_gen = 1;
static lv_obj_t *s_baked[AW_BAKE_N];   // each shown picture (the label is its parent), to take off on close
static void bake_free_cb(lv_event_t *e)   // an image object gone (its label deleted, or taken off): its slot only
{
    lv_obj_t *im = lv_event_get_target(e);
    for (int i = 0; i < AW_BAKE_N; i++) if (s_baked[i] == im) s_baked[i] = NULL;
}
static void pic_free(bake_pic_t *q)
{
    if (!q->d.data) return;
    s_bake_bytes -= q->d.data_size;
    heap_caps_free((void *)q->d.data);
    memset(q, 0, sizeof(*q));
}
static void pics_free_unused(void)   // pictures no label of this fill shows
{
    for (int i = 0; i < AW_BAKE_N; i++) if (s_pic[i].d.data && s_pic[i].gen != s_bake_gen) pic_free(&s_pic[i]);
}
// where the words are (as tight as they are) and what they look like; false: not for a picture
static bool bake_geom(lv_obj_t *l, lv_color_t under, lv_area_t *c, uint32_t *key)
{
    if (lv_obj_get_style_opa_recursive(l, LV_PART_MAIN) < LV_OPA_MAX) return false;   // fading: as it is
    lv_obj_get_coords(l, c);
    const char *t = lv_label_get_text(l);
    const lv_font_t *f = lv_obj_get_style_text_font(l, 0);
    if (!t || !*t || !f) return false;
    lv_point_t sz;
    lv_text_get_size(&sz, t, f, lv_obj_get_style_text_letter_space(l, 0), lv_obj_get_style_text_line_space(l, 0),
                     lv_area_get_width(c), LV_TEXT_FLAG_NONE);
    int32_t w = LV_MIN(sz.x + 4, lv_area_get_width(c));   // a glyph's overhang past its advance
    lv_text_align_t al = lv_obj_get_style_text_align(l, 0);
    if (al == LV_TEXT_ALIGN_RIGHT) c->x1 = c->x2 - w + 1;
    else c->x2 = c->x1 + w - 1;
    if (lv_area_get_width(c) <= 0 || lv_area_get_height(c) <= 0) return false;
    uint32_t h = 2166136261u;
    for (const char *q = t; *q; q++) h = (h ^ (uint8_t)*q) * 16777619u;
    uint32_t v[] = { (uint32_t)(uintptr_t)f, lv_color_to_u32(lv_obj_get_style_text_color(l, 0)), lv_color_to_u32(under),
                     (uint32_t)al, (uint32_t)lv_area_get_width(c), (uint32_t)lv_area_get_height(c),
                     (uint32_t)lv_label_get_long_mode(l) };
    for (int i = 0; i < (int)(sizeof(v) / sizeof(v[0])); i++) h = (h ^ v[i]) * 16777619u;
    *key = h ? h : 1;
    return true;
}
static bool bake_show(lv_obj_t *l, bake_pic_t *q, const lv_area_t *c)   // the picture on the label, its words off
{
    int slot = 0;
    while (slot < AW_BAKE_N && s_baked[slot]) slot++;
    if (slot == AW_BAKE_N) return false;
    q->gen = s_bake_gen;
    lv_obj_t *im = lv_image_create(l);
    s_baked[slot] = im;
    lv_obj_add_event_cb(im, bake_free_cb, LV_EVENT_DELETE, NULL);
    lv_image_set_src(im, &q->d);
    lv_obj_add_flag(im, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_area_t lc;
    lv_obj_get_coords(l, &lc);
    lv_obj_set_pos(im, c->x1 - lc.x1 - lv_obj_get_style_pad_left(l, 0), c->y1 - lc.y1 - lv_obj_get_style_pad_top(l, 0));
    lv_obj_set_style_text_opa(l, LV_OPA_TRANSP, 0);   // the label keeps its place; its words are the picture
    return true;
}
static bake_pic_t *pic_find(uint32_t key)
{
    for (int i = 0; i < AW_BAKE_N; i++) if (s_pic[i].d.data && s_pic[i].key == key) return &s_pic[i];
    return NULL;
}
static bool bake_room(size_t n)
{
    return s_bake_bytes + n <= AW_BAKE_MAX && heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >= AW_BAKE_KEEP_FREE + n
           && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= AW_BAKE_KEEP_BLOCK + n;
}
// reuse_only: a fill's first pass, shows the pictures it already has (no drawing); otherwise bakes what's missing
static bool bake_label(lv_obj_t *l, lv_color_t under, bool reuse_only)   // LVGL task, the list laid out
{
    if (lv_obj_get_child_count(l)) return false;   // shown already
    lv_area_t c;
    uint32_t key;
    if (!bake_geom(l, under, &c, &key)) return false;
    bake_pic_t *have = pic_find(key);
    if (have) return bake_show(l, have, &c);
    if (reuse_only) return false;
    int32_t w = lv_area_get_width(&c), h = lv_area_get_height(&c);
    size_t n = (size_t)w * h * 2;
    if (!bake_room(n)) { pics_free_unused(); if (!bake_room(n)) return false; }   // last fill's leftovers first
    bake_pic_t *q = NULL;
    for (int i = 0; i < AW_BAKE_N && !q; i++) if (!s_pic[i].d.data) q = &s_pic[i];
    if (!q) return false;
    uint16_t *px = heap_caps_aligned_alloc(16, n, MALLOC_CAP_SPIRAM);
    if (!px) return false;
    uint16_t u = lv_color_to_u16(under);
    for (size_t i = 0; i < n / 2; i++) px[i] = u;
    lv_draw_buf_t db;
    lv_draw_buf_init(&db, w, h, LV_COLOR_FORMAT_RGB565, w * 2, px, n);
    lv_layer_t layer;
    lv_layer_init(&layer);
    layer.draw_buf = &db;
    layer.buf_area = c;
    layer.color_format = LV_COLOR_FORMAT_RGB565;
    layer._clip_area = c;
    layer.phy_clip_area = c;
    lv_display_t *dp = lv_obj_get_display(l), *d_old = lv_refr_get_disp_refreshing();
    lv_layer_t *head_old = dp->layer_head;
    dp->layer_head = &layer;
    lv_refr_set_disp_refreshing(dp);
    lv_obj_redraw(&layer, l);
    while (layer.draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    dp->layer_head = head_old;
    lv_refr_set_disp_refreshing(d_old);
    q->key = key;
    q->d = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = w, .h = h, .stride = w * 2 },
        .data_size = n,
        .data = (const uint8_t *)px,
    };
    s_bake_bytes += n;
    if (bake_show(l, q, &c)) return true;
    pic_free(q);
    return false;
}
static void bake_in(lv_obj_t *o, lv_color_t under, int *made, bool reuse_only)
{
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *k = lv_obj_get_child(o, i);
        if (lv_obj_has_flag(k, LV_OBJ_FLAG_FLOATING) || lv_obj_has_flag(k, LV_OBJ_FLAG_HIDDEN)) continue;   // the tile
        if (lv_obj_check_type(k, &lv_label_class)) { if (bake_label(k, under, reuse_only)) (*made)++; }
        else if (!lv_obj_check_type(k, &lv_image_class)) bake_in(k, under, made, reuse_only);   // a camera card's column
    }
}
// The pictures back to PSRAM, the labels drawing their own words again: on every close and when the
// made-ahead Alerts is dropped, so they're held only while Alerts is open or made ahead on an idle home
// (20 Dec review: a list stays built after a close, and 300-450 KB held all day starved the pull and the
// Nest player on 19 Dec). The next fill bakes again.
static void cards_unshow(bool keep);
static void cards_unbake(void) { cards_unshow(false); }
// keep: the pictures stay for the next fill (what the made-ahead list shows changed: most words are the same)
static void cards_unshow(bool keep)   // LVGL task, lock held
{
    rest_drop();
    if (s_bake_t) lv_timer_pause(s_bake_t);   // a close or a drop stops the steps: nothing baked into a hidden list
    for (int i = 0; i < AW_BAKE_N; i++) {
        lv_obj_t *im = s_baked[i];
        if (!im) continue;
        lv_obj_t *l = lv_obj_get_parent(im);
        lv_obj_delete(im);   // bake_free_cb: the slot cleared
        if (l) lv_obj_remove_local_style_prop(l, LV_STYLE_TEXT_OPA, 0);
    }
    if (!keep) for (int i = 0; i < AW_BAKE_N; i++) pic_free(&s_pic[i]);   // the bytes back
}
// One card a step, only while nothing moves (live log 20 Dec: all at once was 112-131 ms in the LVGL task
// on every fill, a hitch when a pull filled the list): the first frames draw the words live, then card by card
// they become pictures, each step about a card's worth (~17 ms) and none while a finger is down, the list
// scrolls, or Alerts is pulled, lifted or springing.
#define AW_BAKE_STEP_MS 40
static uint32_t s_bake_i;
static int32_t s_bake_sy;
static int64_t s_bake_us;
static bool bake_still(void)
{
    if (list_moving()) return false;
    lv_indev_t *in = lv_indev_get_next(NULL);
    for (; in; in = lv_indev_get_next(in))
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED) return false;
    int32_t y = lv_obj_get_scroll_y(s_list);
    bool still = y == s_bake_sy;
    s_bake_sy = y;   // a throw: still moving since the last step
    return still;
}
static void bake_step_cb(lv_timer_t *t)
{
    if (!s_list || s_list_page != 3 || s_filled_page != 3) { lv_timer_pause(t); return; }
    if (!bake_still()) return;
    if (s_rest_n) { rest_step(); return; }   // every card first
    lv_timer_set_period(t, AW_BAKE_STEP_MS);
    int64_t t0 = esp_timer_get_time();
    lv_obj_update_layout(s_list);
    uint32_t n = lv_obj_get_child_count(s_list);
    int made = 0;
    for (; s_bake_i < n && !made; s_bake_i++) {   // the next card (the title row and the rest are skipped)
        lv_obj_t *slot = lv_obj_get_child(s_list, s_bake_i);
        uint32_t m = lv_obj_get_child_count(slot);
        for (uint32_t j = 0; j < m; j++) {
            lv_obj_t *c = lv_obj_get_child(slot, j);
            if (!lv_obj_get_user_data(c) || lv_obj_get_style_bg_opa(c, 0) < LV_OPA_COVER) continue;   // a card: solid
            bake_in(c, lv_obj_get_style_bg_color(c, 0), &made, false);
        }
    }
    s_bake_made += made;
    s_bake_us += esp_timer_get_time() - t0;
    if (s_bake_i < n) return;
    lv_timer_pause(t);
    pics_free_unused();   // words no card shows any more
    use_log("alerts words baked: %lu labels (%lu kept), %u KB, %d ms in steps", (unsigned long)s_bake_made, (unsigned long)s_bake_reused,
            (unsigned)(s_bake_bytes / 1024), (int)(s_bake_us / 1000));
}
static void cards_bake(void)   // LVGL task: the Alerts list just filled; its cards are baked in steps from now
{
    s_bake_gen++;   // what this fill shows is marked with it; the rest is freed after its steps
    int reused = 0;
    lv_obj_update_layout(s_list);
    uint32_t n = lv_obj_get_child_count(s_list);
    for (uint32_t i = 0; i < n; i++) {   // the pictures it already has: shown at once, never drawn again
        lv_obj_t *slot = lv_obj_get_child(s_list, i);
        uint32_t m = lv_obj_get_child_count(slot);
        for (uint32_t j = 0; j < m; j++) {
            lv_obj_t *c = lv_obj_get_child(slot, j);
            if (!lv_obj_get_user_data(c) || lv_obj_get_style_bg_opa(c, 0) < LV_OPA_COVER) continue;
            bake_in(c, lv_obj_get_style_bg_color(c, 0), &reused, true);
        }
    }
    s_bake_i = 0;
    s_bake_reused = (uint32_t)reused;
    s_bake_made = reused;
    s_bake_us = 0;
    s_bake_sy = INT32_MIN;   // the first step only notes where the list is
    if (!s_bake_t) s_bake_t = lv_timer_create(bake_step_cb, AW_BAKE_STEP_MS, NULL);
    lv_timer_set_period(s_bake_t, s_rest_n ? AW_REST_STEP_MS : AW_BAKE_STEP_MS);
    lv_timer_resume(s_bake_t);
}

// The same Watch-style alert card for another caller (Voice chat beta's answer card, 19 Dec):
// the fill, the 1 px edge, the padding, the age, the bold title and grey body, and
// the corner tile, here holding `face` (the pal's small still) or left in `tile_rgb`. No slot, no
// swipe: the caller adds the taps. Lock held.
lv_obj_t *watch_alert_card_make(lv_obj_t *parent, int w, const char *title, const char *body, const char *age,
                                const lv_image_dsc_t *face, uint32_t tile_rgb, int body_max)
{
    lv_obj_t *c = box(parent, w, LV_SIZE_CONTENT, UI_CARD_RADIUS + 2, AW_FILL);
    lv_obj_set_style_bg_opa(c, AW_FILL_OPA, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(c, AW_EDGE_OPA, 0);
    lv_obj_set_style_pad_left(c, AW_PAD_X, 0);
    lv_obj_set_style_pad_right(c, AW_PAD_X, 0);
    lv_obj_set_style_pad_top(c, AW_PAD_TOP, 0);
    lv_obj_set_style_pad_bottom(c, AW_PAD_BOT, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(c, LV_OBJ_FLAG_OVERFLOW_VISIBLE);   // the tile sticks out
    lv_obj_t *a = label(c, &inter_semibold_17, AW_AGE_COL, age ? age : "now");
    lv_obj_set_width(a, w - 2 * AW_PAD_X);
    lv_obj_set_style_text_align(a, LV_TEXT_ALIGN_RIGHT, 0);
    int tw = w - 2 * AW_PAD_X;
    aw_text(c, &inter_semibold_24, 0xFFFFFF, title, tw, AW_TITLE_MAX);
    lv_obj_set_style_margin_bottom(aw_text(c, &inter_regular_23, AW_BODY_COL, body, tw, body_max > 0 ? body_max : AW_BODY_MAX), 0, 0);
    // with a face (the pal, already round in its own disc): a round tile it fills; else the square tile
    lv_obj_t *tile = box(c, AW_TILE, AW_TILE, face ? LV_RADIUS_CIRCLE : AW_TILE_R, tile_rgb);
    lv_obj_add_flag(tile, LV_OBJ_FLAG_FLOATING);
    lv_obj_set_pos(tile, AW_TILE_X - AW_PAD_X, -AW_TILE_UP - AW_PAD_TOP);
    if (face) {   // the picture's own round alpha: no clip_corner (a layer per frame)
        lv_obj_set_style_bg_opa(tile, LV_OPA_TRANSP, 0);
        lv_obj_t *im = lv_image_create(tile);
        lv_image_set_src(im, face);
        lv_image_set_inner_align(im, LV_IMAGE_ALIGN_STRETCH);
        lv_obj_set_size(im, AW_TILE, AW_TILE);
        lv_obj_center(im);
        lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_add_event_cb(c, aw_ext_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    lv_obj_refresh_ext_draw_size(c);
    return c;
}

// Drag test (POST /api/show "alertdrag"): the first card is dragged right and back for
// 4 s, over the red, as a finger would, and frames drawn and render time are logged
// (11 Dec)
static lv_timer_t *s_dt_timer;
static lv_obj_t *s_dt_card;
static int64_t s_dt_t0, s_dt_start, s_dt_render;
static int s_dt_frames, s_dt_max, s_dt_step;
static void dt_render_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { s_dt_start = now; return; }
    if (!s_dt_start) return;
    int ms = (int)((now - s_dt_start) / 1000);
    s_dt_render += now - s_dt_start;
    s_dt_start = 0;
    s_dt_frames++;
    if (ms > s_dt_max) s_dt_max = ms;
}
static void dt_tick(lv_timer_t *t)
{
    if (esp_timer_get_time() - s_dt_t0 > 4000000 || s_view != W_LIST || !s_dt_card) {
        lv_display_remove_event_cb_with_user_data(lv_display_get_default(), dt_render_cb, NULL);
        if (s_dt_card && s_view == W_LIST) { card_x(s_dt_card, 0); slot_red(slot_of(s_dt_card), false); }
        ESP_LOGI(TAG, "alertdrag: %d frames in 4 s (%.1f fps), render avg %d ms, max %d ms", s_dt_frames,
                 s_dt_frames / 4.0f, s_dt_frames ? (int)(s_dt_render / 1000 / s_dt_frames) : 0, s_dt_max);
        lv_timer_delete(t);
        s_dt_timer = NULL;
        s_dt_card = NULL;
        ui_meas_end("alerts card drag");
        s_card_busy = false;
        return;
    }
    // right to 228 and back, then left (both sides of the red)
    int x = (s_dt_step % 40) < 20 ? (s_dt_step % 20) * 12 : (20 - s_dt_step % 20) * 12;
    if ((s_dt_step / 40) % 2) x = -x;
    card_x(s_dt_card, x);
    s_dt_step++;
}

// Behind the stack: the gradient behind Messages (ui_backdrop, the library Music and the chat use, 13 Dec).
// Since 22 Dec
//  the same colours for every pal
// (PUFFS_PURPLE_*), so Alerts draws the very bands Messages uses (nav_chat_bands): a second view of them, nothing of its own
// to make or read off the pal; held only while a view shows (27 Dec: nav_chat_bands_take, freed by nav's tick). (13-22 Dec it read the
// pal's frame, ~50 ms, and made its own 141 KB of bands at an open; 11-13 Dec a blurred picture of the pal.)
static bool over_gradient(void) { return s_stack_bg && !lv_obj_has_flag(s_stack_bg, LV_OBJ_FLAG_HIDDEN); }
static void stack_backdrop_off(void);
static void stack_backdrop(bool on)
{
    if (on && !s_stack_bg) {
        s_stack_bg = ui_backdrop_create(nav_chat_bands(), lv_layer_top(), 466);
        nav_chat_bands_view(s_stack_bg);   // one showing keeps the bands (freed while none does: 27 Dec)
        split_watch(s_stack_bg, false);   // the scroll split: returns at once unless a pass is scrolling
    }
    if (on && nav_chat_bands_take()) {   // made already, or taken now, first (the rescue before plain black)
        lv_obj_remove_flag(s_stack_bg, LV_OBJ_FLAG_HIDDEN);
        backdrop_on_screen(!nav_chat_open() && !nav_panel_open());   // home's screen draws nothing under it
        lv_obj_set_style_bg_opa(s_list, LV_OPA_TRANSP, 0);   // the gradient shows through the page
        return;
    }
    stack_backdrop_off();
}
static void stack_backdrop_off(void)   // hidden; the bands stay (Messages' own)
{
    if (s_list) lv_obj_set_style_bg_opa(s_list, LV_OPA_COVER, 0);
    if (s_stack_bg) {
        lv_obj_add_flag(s_stack_bg, LV_OBJ_FLAG_HIDDEN);
        backdrop_on_screen(false);
        lv_obj_set_style_translate_y(s_stack_bg, 0, 0);
    }
}

static bool over_gradient(void);
// What the Alerts page shows (ids, words, age labels, count), at its last fill: a poll answer, the minute's age
// refill or a new open with the same fingerprint keeps the list (and its baked words) as it is (20 Dec:
// every pull filled and baked the list again, 50-233 ms, though nothing on it had changed).
static uint32_t alerts_sig(void);
static uint32_t s_filled_sig;
static bool list_same(int page) { return page == 3 && s_filled_page == 3 && alerts_sig() == s_filled_sig; }

static uint32_t s_fill_n;   // list fills so far: did a pull's list_open build it (its log line)
static void list_fill(void)
{
    s_fill_n++;
    s_list_stale = false;
    if (s_list_page == 3) s_filled_sig = alerts_sig();
    s_filled_page = s_list_page;
    s_filled_grad = over_gradient();
    s_filled_ms = now_ms();
    rest_free();
    lv_obj_clean(s_list);
    s_cd.c = NULL;
    s_card_busy = false;
    if (s_list_page == P_NOW) { now_page(s_list); lv_obj_set_flag(s_list_strip, LV_OBJ_FLAG_CLICKABLE, !now_scrolls()); return; }   // (it takes s_mu itself, for the newest alert)
    char t[96], a[24];
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (s_list_page == 3) {
        page_title(s_list, "Alerts", false);
        lv_obj_set_style_bg_opa(lv_obj_get_child(s_list, -1), LV_OPA_TRANSP, 0);   // the blurred pal shows behind it
        if (s_d.n == 0 || ac_on()) {
            lv_obj_t *r = row(s_list, 120);
            lv_obj_t *l = shadowed(label(r, &inter_bold_28, 0xFFFFFF, "You're all caught up"));
            lv_obj_center(l);
        }
        if (ac_on()) ac_undo_rows(s_list);   // (one that came meanwhile: after the 6 s)
        else { alert_cards(s_list); ac_all_row(s_list); }
    } else if (s_list_page == 0) {
        // the Watching app manages your watches only (iOS redesign 10, 12 Dec):
        // alerts live in the Alerts list and new watches are set up in Messages
        page_title(s_list, "Watching", false);
        if (s_d.nw == 0) {
            lv_obj_t *r = row(s_list, 64);
            two_lines(r, W_PAD + 4, "Nothing yet", NULL, 400);
            lv_obj_set_style_text_color(lv_obj_get_child(r, 0), lv_color_hex(0x8A8A8A), 0);
        }
        for (int i = 0; i < s_d.nw; i++) wcard(s_list, &s_d.watches[i], i);
        lv_obj_t *f = shadowed(label(s_list, &inter_semibold_16, 0x98989F, "Ask Puffs to watch something"));
        lv_obj_set_style_margin_top(f, 4, 0);
        // the sources page (a Settings page, kept as it is): reached from here, as before
        lv_obj_t *r = row(s_list, 64);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        ui_press_click(r);   // as wide as the screen: the tap hook skips it (20 Dec)
        lv_obj_add_event_cb(r, list_page_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);
        lv_obj_t *l = shadowed(label(r, &inter_semibold_16, 0x0A84FF, "Sources"));
        lv_obj_center(l);
    } else if (s_list_page == 2) {   // one watch: what it looks for, how it's going, Pause and Delete
        if (s_sel >= s_d.nw) { s_list_page = 0; xSemaphoreGive(s_mu); list_fill(); return; }
        wwatch_t *w = &s_d.watches[s_sel];
        page_title(s_list, "Watch", true);
        lv_obj_t *tl = label(s_list, &inter_bold_28, 0xF2F2F2, w->title);
        lv_obj_set_width(tl, 380);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_CENTER, 0);
        caption(s_list, "LOOKS FOR");
        lv_obj_t *ln = label(s_list, &inter_regular_28, 0xECECEC, w->line);
        lv_obj_set_width(ln, 380);
        lv_label_set_long_mode(ln, LV_LABEL_LONG_MODE_WRAP);
        caption(s_list, w->paused ? "PAUSED" : "LATEST");
        lv_obj_t *st = label(s_list, &inter_regular_28, 0x9A9A9A, w->status);
        lv_obj_set_width(st, 380);
        lv_label_set_long_mode(st, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_t *br = box(s_list, 466, 90, 0, 0x000000);
        lv_obj_set_style_bg_opa(br, LV_OPA_TRANSP, 0);
        lv_obj_add_flag(br, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_t *pb = button(br, 170, 64, COL_BTN, w->paused ? "Resume" : "Pause", pause_cb, NULL);
        lv_obj_align(pb, LV_ALIGN_CENTER, -95, 6);
        lv_obj_t *db = button(br, 170, 64, COL_NO, "Delete", delete_cb, NULL);
        lv_obj_align(db, LV_ALIGN_CENTER, 95, 6);
    } else {
        page_title(s_list, "Watch", true);
        toggle_row(s_list, LV_SYMBOL_LIST, "To-do list", "Lists/To-Do", s_d.todo, "todo");
        snprintf(t, sizeof(t), "%d made", s_d.nd);
        toggle_row(s_list, LV_SYMBOL_EDIT, "Drafts", t, s_d.drafts_on, "drafts");
        lv_obj_t *r = row(s_list, 72);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        ui_press_click(r);
        lv_obj_add_event_cb(r, every_cycle_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *ic = label(r, &lv_font_montserrat_28, W_ICON, LV_SYMBOL_REFRESH);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, W_PAD, 0);
        if (s_d.last_check >= 0) snprintf(t, sizeof(t), "Last check %s", age_text(s_d.last_check, a, sizeof(a)));
        else snprintf(t, sizeof(t), "Not checked yet");
        two_lines(r, W_PAD + 46, "How often", t, 220);
        snprintf(t, sizeof(t), "%d min", s_d.every);
        lv_obj_t *v = label(r, &inter_regular_28, 0x9A9A9A, t);
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, -W_PAD - 28, 0);
        chevron(r);
        if (*s_d.note) {
            lv_obj_t *n = label(s_list, &inter_semibold_16, 0x8A8A8A, s_d.note);
            lv_obj_set_width(n, 340);
            lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
        }
        lv_obj_t *f = label(s_list, &inter_semibold_16, 0x6A6A6A, "Puffs only makes drafts. You send them.");
        lv_obj_set_style_margin_top(f, 12, 0);
    }
    xSemaphoreGive(s_mu);
    if (lv_obj_get_parent(s_list) == lv_layer_top()) ui_sheet_grabber(s_list, UI_SHEET_GRAB_Y);   // not the swipe-back copy underneath
    if (s_list_page == 3) cards_bake();
}
// Watching (page 0) filled into dst, for under a swipe back: list_fill as it is, pointed at dst for
// the moment, with the list's own state put back after
static void list_fill_under(lv_obj_t *dst)
{
    lv_obj_t *l = s_list;
    int pg = s_list_page;
    bool busy = s_card_busy;
    __typeof__(s_cd.c) cd = s_cd.c;
    s_list = dst;
    s_list_page = 0;
    list_fill();
    s_list = l;
    s_list_page = pg;
    s_card_busy = busy;
    s_cd.c = cd;
}

// Swipe back from a watch or Sources follows the finger (ui_page_follow_back, shared, 17 Dec):
// Watching is drawn underneath, in a box that clips it to the left of the page (the
// pages are see-through over the pal's gradient). Built for the drag only, emptied after.
static lv_obj_t *s_under, *s_under_in;
static bool wb_can(void) { return s_view == W_LIST && (s_list_page == 1 || s_list_page == 2) && !s_sheet_drag; }
static lv_obj_t *wb_under(void)
{
    if (!s_under) {
        s_under = lv_obj_create(lv_layer_top());   // the clip: no layout, so narrowing it moves nothing
        lv_obj_remove_style_all(s_under);
        lv_obj_remove_flag(s_under, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(s_under, 466, 466);
        s_under_in = lv_obj_create(s_under);       // the page, laid out as in the list
        lv_obj_remove_style_all(s_under_in);
        lv_obj_remove_flag(s_under_in, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(s_under_in, 466, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(s_under_in, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(s_under_in, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_top(s_under_in, UI_SHEET_TOP, 0);   // as s_list
        lv_obj_set_style_pad_row(s_under_in, 0, 0);
    }
    list_fill_under(s_under_in);
    lv_obj_remove_flag(s_under, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_to_index(s_under, lv_obj_get_index(s_list));   // just under the list, over the gradient
    return s_under;
}
static void wb_gone(void)
{
    lv_obj_add_flag(s_under, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clean(s_under_in);
}
static void wb_done(void)
{
    wb_gone();
    s_list_page = 0;
    list_fill();
    lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);
}
// the list lifts its own way when short (ui_sheet_pull): no stretch from the library
static const ui_back_t s_wb = { wb_can, wb_under, wb_done, wb_gone, true, true };

static void list_open(int page);
static void (close_lift_begin)(void), (sw_apply)(void *o, int32_t v), (sw_done_back)(void *o);   // below
// Watching joins the apps (20 Dec), and Alerts with it (29 Dec: Now has the pull down): they slide up
// from the bottom as one picture, the pal held under it, and a pull down takes them home (ui_sheet_pull).
static void open_from_below(int page)
{
    list_open(page);
    bsp_display_lock(-1);
    if (s_view == W_LIST && !s_pulling) {
        gp_spring_stop(&s_sw_y);
        close_lift_begin();        // one picture, the pal held
        avatar_cover(false);       // home under it as it rises
        sw_apply(NULL, 466);
        gp_spring(&s_sw_y, sw_apply, sw_done_back, 466, 0, 0, 0.40f, 0.90f);
    }
    bsp_display_unlock();
}
void watch_open_list(void) { open_from_below(0); }
void watch_open_alerts(void) { open_from_below(P_ALERTS); }   // the drawer's Alerts
void watch_show_stack(void)   // /api/show "alerts" (screenshots): the stack, as the badge opens it
{
    bsp_display_lock(-1);
    close_all();
    bsp_display_unlock();
    list_open(3);
}
void watch_drag_test(void)
{
    if (s_dt_timer) return;
    bsp_display_lock(-1);
    close_all();
    bsp_display_unlock();
    list_open(3);   // takes the lock itself
    bsp_display_lock(-1);
    lv_obj_t *slot = s_list && lv_obj_get_child_count(s_list) > 1 ? lv_obj_get_child(s_list, 1) : NULL;   // after the title
    s_dt_card = slot && lv_obj_get_child_count(slot) == 2 ? lv_obj_get_child(slot, 1) : NULL;
    if (s_dt_card) {
        s_card_busy = true;
        s_dt_t0 = esp_timer_get_time();
        s_dt_frames = s_dt_max = s_dt_step = 0;
        s_dt_render = s_dt_start = 0;
        ui_meas_begin("alerts card drag");   // the 4 s test drag (tear meter, 27 Dec)
        lv_display_t *d = lv_display_get_default();
        lv_display_add_event_cb(d, dt_render_cb, LV_EVENT_RENDER_START, NULL);
        lv_display_add_event_cb(d, dt_render_cb, LV_EVENT_RENDER_READY, NULL);
        s_dt_timer = lv_timer_create(dt_tick, 16, NULL);
    } else ESP_LOGI(TAG, "alertdrag: no card to drag");
    bsp_display_unlock();
}
void watch_perf_seed(int n)   // /api/show "alertseed N": N made-up alerts; 0: the real ones back
{
    static const char *type[] = { "reply", "todo", "invite" };   // the bridge's real types ("mail" was none of them)
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (n > 6) n = 6;
    if (n > 0) {
        memset(s_d.items, 0, sizeof(s_d.items));
        for (int i = 0; i < n; i++) {
            witem_t *w = &s_d.items[i];
            snprintf(w->id, sizeof(w->id), "perf-%d", i + 1);
            snprintf(w->title, sizeof(w->title), "Perf test alert %d", i + 1);
            snprintf(w->source, sizeof(w->source), "mail");
            snprintf(w->question, sizeof(w->question), "A made-up alert for the frame-rate run. It asks nothing and is sent nowhere. Reply by Friday?");
            snprintf(w->type, sizeof(w->type), "%s", type[i % 3]);
            w->age = 5 + i * 17;
        }
        s_d.n = s_d.count = n;
        s_perf_until = now_ms() + 60000;
    } else if (s_perf_until) {
        s_d.n = s_d.count = 0;
        s_perf_until = 0;
        s_poll_now = true;   // the bridge's list again
    }
    s_d.fresh = true;
    xSemaphoreGive(s_mu);
}
void watch_perf_pos(void)   // /api/show "alertpos": where the first card is (and whether it is a made-up one)
{
    bsp_display_lock(-1);
    lv_obj_t *slot = s_list && s_view == W_LIST && lv_obj_get_child_count(s_list) > 1 ? lv_obj_get_child(s_list, 1) : NULL;
    lv_obj_t *c = slot && lv_obj_get_child_count(slot) == 2 ? lv_obj_get_child(slot, 1) : NULL;
    const char *id = c ? lv_obj_get_user_data(c) : NULL;
    lv_area_t a = { 0 };
    if (c) { lv_obj_update_layout(s_list); lv_obj_get_coords(c, &a); }
    perf_note("{\"k\":\"alertpos\",\"card\":%s,\"perf\":%s,\"cards\":%d,\"x1\":%d,\"y1\":%d,\"x2\":%d,\"y2\":%d}",
              c ? "true" : "false", id && perf_alert(id) && now_ms() < s_perf_until ? "true" : "false",
              s_list ? (int)lv_obj_get_child_count(s_list) - 1 : 0, (int)a.x1, (int)a.y1, (int)a.x2, (int)a.y2);
    bsp_display_unlock();
}
static void open_alert_stack(void) { close_all(); open_from_below(P_ALERTS); }   // Classic's badge (11 Dec)
static void list_open(int page)
{
    bsp_display_lock(-1);
    if (!s_list) {
        s_list = box(lv_layer_top(), 466, 466, 0, 0x000000);
        lv_obj_add_flag(s_list, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC);
        ui_page_follow_back(s_list, &s_wb);   // the shared rubber band past the ends, and swipe back follows the finger (ui_drag); a short list lifts its own way (ui_sheet_pull)
        lv_obj_remove_flag(s_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
        lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(s_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(s_list, 0, 0);
        ui_cache_list(s_list);   // a settled card's text and icon are drawn once, then replayed (ui_cache.c)
        lv_obj_add_event_cb(s_list, list_gesture_cb, LV_EVENT_GESTURE, NULL);
        lv_obj_add_event_cb(s_list, ac_scroll_cb, LV_EVENT_SCROLL, NULL);
        lv_obj_add_event_cb(s_list, split_scroll_cb, LV_EVENT_SCROLL, NULL);   // the scroll split: each move (a pass only)
        ui_arcbar_attach(s_list);   // the curved bar along the glass (22 Dec)
        ui_meas_scroll(s_list, "alerts scroll");   // tear meter (27 Dec)
        lv_display_add_event_cb(lv_display_get_default(), rest_refr_cb, LV_EVENT_REFR_START, NULL);   // no empty slot is ever drawn
        s_list_strip = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(s_list_strip);
        lv_obj_set_size(s_list_strip, 466, 66);
        lv_obj_set_pos(s_list_strip, 0, 400);
        lv_obj_add_flag(s_list_strip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(s_list_strip, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(s_list_strip, list_gesture_cb, LV_EVENT_GESTURE, NULL);
        ui_sheet_grabber(s_list_strip, NOW_GRAB_Y - DRAG_HOME_STRIP_Y);   // the shared bar, under Now's rows
        ui_sheet_pull_add(&NOW_PULL);
        ui_sheet_pull_add(&APP_PULL);
        nav_alerts_made(s_list);   // deleted once it has closed (apps_free)
    }
    // Now, the top sheet, has its bar at the bottom (a swipe up closes it) and scrolls its own page (now_scroll.h); the others' is at their top
    hide(s_list_strip, page != P_NOW);
    lv_obj_move_foreground(s_list_strip);
    lv_obj_set_style_pad_top(s_list, page == P_NOW ? 0 : UI_SHEET_TOP, 0);
    lv_obj_set_style_pad_bottom(s_list, page == P_NOW ? 0 : 90, 0);
    if (page == P_NOW) lv_obj_remove_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
    else lv_obj_add_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
    s_list_page = page;
    stack_backdrop(page != P_NOW);   // the purple gradient (Messages' bands); Now is black (29 Dec)
    // (after the backdrop: its rows are see-through over a gradient); the same list as last time is kept
    bool same = list_same(page);   // nothing on it changed: neither stale nor too old
    if (page == P_NOW || list_refill_needed(s_list_stale && !same, s_filled_page, page, s_filled_grad, over_gradient(),
                           same ? 0 : now_ms() - s_filled_ms)) list_fill();
    lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);
    ui_sheet_grabber(s_list, page != P_NOW ? UI_SHEET_GRAB_Y : -1);
    hide(s_list, false);
    if (!s_pulling) avatar_cover(true);   // a pull keeps home showing below until it settles
    s_view = W_LIST;
    s_poll_now = true;
    bsp_display_unlock();
    ESP_LOGI(TAG, "%s opened: %d waiting", page_name(), s_d.count);
}

// ---------------------------------------------------- swipe away, finger-tracked
// Like the app drawer and Chat (9 Dec): from the bottom of a card,
// draft or the list the page follows the finger up, then springs off to home
// or back, with the same physics (gesture_physics.c). Polled from watch_tick,
// so buttons and scrolling underneath keep their own touches.
// (s_sw_y, declared above) the page's offset, px (0 = in place, -466 = gone)
static lv_obj_t *view_root(void)
{
    return s_view == W_LIST ? s_list : NULL;
}
// The pull moves one picture (19 Dec: jerky; real use 15:53: 11.6 and 16.4 fps,
// frames up to 69 ms, 7 rows, over the gradient). The gradient, the cards with their text and shadows and
// the home bar were all drawn again for every frame of the slide; now they are drawn once as the pull
// begins, into one opaque 466 x 466 picture (PSRAM, 434 KB, only while it moves), and the live list
// comes back the moment it settles. No room for it: the live list moves, as before.
static lv_obj_t *s_pull_img;
static void pull_press_cb(lv_event_t *e);
static lv_obj_t *s_pull_cover;   // its opaque twin on home's screen (pull_cover_sync)
// In one piece when one is free, else in the fewest bands that fit (29 Dec, after two talks: PSRAM 1105 KB free
// but its largest piece 336, so three pulls drew the live list, 25-27 fps against 32-38): s_pull_img holds one image a
// band, one under the other, and is what moves. s_pull_px is the first band (NULL: no picture), s_pull_n how many
static lv_image_dsc_t s_pull_dsc[UI_SHOT_BANDS];
static uint16_t *s_pull_px, *s_pull_more[UI_SHOT_BANDS];   // the bands after the first, by index (none in one piece)
static int s_pull_n;
#define PULL_FLOOR (UI_SLIDE_FLOOR_KB * 1024)   // left free after a picture in bands, as every slide
static bool s_pull_live[3];   // which of the backdrop, the list and its strip were showing
static lv_obj_t *pull_part(int i) { return i == 0 ? s_stack_bg : i == 1 ? s_list : s_list_strip; }
static uint16_t *pull_band(int i) { return i ? s_pull_more[i] : s_pull_px; }
static bool pull_blocks(void)   // the picture's memory, all of it or none
{
    const size_t whole = (size_t)466 * 466 * 2;
    size_t free_now, largest;
    s_pull_n = 1;
    bigbuf_room(&free_now, &largest);   // (a pooled or lent frame block counts)
    s_pull_px = largest >= whole + UI_SHOT_PIECE_SLACK ? bigbuf_get(whole, false) : NULL;
    if (s_pull_px) return true;
    int n = ui_shot_bands_for(466, 466, heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), heap_caps_get_free_size(MALLOC_CAP_SPIRAM), PULL_FLOOR);
    for (; n && n <= UI_SHOT_BANDS; n++) {
        int i = 0;
        for (; i < n; i++) {
            uint16_t *b = heap_caps_aligned_alloc(16, ui_shot_band_bytes(466, 466, n), MALLOC_CAP_SPIRAM);
            if (!b) break;
            if (i) s_pull_more[i] = b; else s_pull_px = b;
        }
        if (i == n) { s_pull_n = n; return true; }
        // the largest piece took one band, not the next (31 Dec: 1,034 KB free, largest 336, drawn live): smaller ones, as ui_shot_take
        while (i-- > 1) { heap_caps_free(s_pull_more[i]); s_pull_more[i] = NULL; }
        heap_caps_free(s_pull_px);
        s_pull_px = NULL;
    }
    return false;   // not even in the smallest: the live list moves
}
static bool pull_pic_take(void)   // LVGL task, the list just opened in place (translate 0)
{
    if (!s_list) return false;
    pull_blocks();
    if (!s_pull_px) return false;
    lv_display_t *d = lv_obj_get_display(s_list), *d_old = lv_refr_get_disp_refreshing();
    lv_layer_t *head_old = d->layer_head;
    lv_refr_set_disp_refreshing(d);
    rest_show();
    lv_obj_update_layout(lv_layer_top());
    for (int i = 0; i < 3; i++) s_pull_live[i] = pull_part(i) && !lv_obj_has_flag(pull_part(i), LV_OBJ_FLAG_HIDDEN);
    const int rows = (466 + s_pull_n - 1) / s_pull_n;   // in each band (the last may have fewer)
    for (int b = 0; b < s_pull_n; b++) {
        const int h = 466 - b * rows < rows ? 466 - b * rows : rows;
        const uint32_t bytes = (uint32_t)(466 * h * 2);
        lv_draw_buf_t db;
        lv_draw_buf_init(&db, 466, h, LV_COLOR_FORMAT_RGB565, 466 * 2, pull_band(b), bytes);
        memset(pull_band(b), 0, bytes);   // black where nothing is drawn (the list's own black)
        lv_layer_t layer;
        lv_layer_init(&layer);
        lv_area_t a = { 0, b * rows, 465, b * rows + h - 1 };
        layer.draw_buf = &db;
        layer.buf_area = a;
        layer.color_format = LV_COLOR_FORMAT_RGB565;
        layer._clip_area = a;
        layer.phy_clip_area = a;
        d->layer_head = &layer;
        for (int i = 0; i < 3; i++)   // in their order on the top layer: the gradient under the list
            if (s_pull_live[i]) lv_obj_redraw(&layer, pull_part(i));
        while (layer.draw_task_head) {
            lv_draw_dispatch_wait_for_request();
            lv_draw_dispatch();
        }
        s_pull_dsc[b] = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = 466, .h = h, .stride = 466 * 2 },
            .data_size = bytes,
            .data = (const uint8_t *)pull_band(b),
        };
    }
    d->layer_head = head_old;
    lv_refr_set_disp_refreshing(d_old);
    if (!s_pull_img) {
        s_pull_img = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(s_pull_img);
        lv_obj_remove_flag(s_pull_img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(s_pull_img, 466, 466);
        lv_obj_set_pos(s_pull_img, 0, 0);
        lv_obj_add_event_cb(s_pull_img, pull_press_cb, LV_EVENT_PRESSED, NULL);
    }
    while ((int)lv_obj_get_child_count(s_pull_img) < s_pull_n) lv_obj_remove_flag(lv_image_create(s_pull_img), LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    for (int b = 0; b < s_pull_n; b++) {
        lv_obj_t *im = lv_obj_get_child(s_pull_img, b);
        lv_image_set_src(im, &s_pull_dsc[b]);
        lv_obj_set_pos(im, 0, b * rows);
        lv_obj_remove_flag(im, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_move_to_index(s_pull_img, lv_obj_get_index(s_list));   // where the list is: over home, under the rest
    lv_obj_remove_flag(s_pull_img, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 3; i++) if (s_pull_live[i]) lv_obj_add_flag(pull_part(i), LV_OBJ_FLAG_HIDDEN);
    return true;
}
static void pull_pic_drop(bool back)   // back: the live list shows again, where the picture was
{
    if (!s_pull_px) return;
    if (back && s_pull_live[0]) nav_chat_bands_take();   // a long pull: the bands may have gone meanwhile (27 Dec)
    if (back)
        for (int i = 0; i < 3; i++) if (s_pull_live[i]) lv_obj_remove_flag(pull_part(i), LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_pull_img, LV_OBJ_FLAG_HIDDEN);
    if (s_pull_cover) lv_obj_add_flag(s_pull_cover, LV_OBJ_FLAG_HIDDEN);   // home draws again
    for (int b = 0; b < s_pull_n; b++) {
        lv_obj_t *im = lv_obj_get_child(s_pull_img, b);
        lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN);
        lv_image_set_src(im, NULL);
        lv_image_cache_drop(&s_pull_dsc[b]);
        if (b) { heap_caps_free(s_pull_more[b]); s_pull_more[b] = NULL; }
    }
    if (s_pull_n > 1) heap_caps_free(s_pull_px);   // a band is no use to the next taker of a whole one
    else bigbuf_drop(s_pull_px);
    s_pull_px = NULL;
    s_pull_n = 0;
}

// The pull's picture is on the top layer, and LVGL draws the active screen under the top layer in full, with no
// cover check across them (lv_refr.c refr_area_part): every pull frame drew home's backdrop, clock, held pal and
// buttons under the opaque picture, then the picture over them (20 Dec real use: 27-31 fps, ~24 ms of drawing
// a frame). An opaque black twin on home's screen, top of it, where the picture is: LVGL's cover check finds it,
// so home's screen draws nothing under the picture (a fill of the twin's black, then the picture). Never seen: the
// picture is opaque over it. Shown only while the picture is.
static void pull_cover_gone_cb(lv_event_t *e) { (void)e; s_pull_cover = NULL; }   // its screen went: no stale pointer
// Now at rest is as opaque, but black, with no gradient on home's screen to do this (backdrop_on_screen): its scroll drew
// home's clock and buttons under it in every frame, 18 fps (30 Dec). Gone before it moves without its picture.
static bool now_rests(void) { return s_view == W_LIST && s_list_page == P_NOW && s_list && !s_pulling && s_sw_y == 0 && !nav_chat_open() && !nav_panel_open(); }
static void pull_cover_sync(void)
{
    const bool pic = s_pull_px && s_pull_img && !lv_obj_has_flag(s_pull_img, LV_OBJ_FLAG_HIDDEN);
    bool on = pic || now_rests();
    if (!on) { if (s_pull_cover) lv_obj_add_flag(s_pull_cover, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_t *scr = lv_screen_active();
    if (!s_pull_cover) {
        s_pull_cover = lv_obj_create(scr);
        lv_obj_remove_style_all(s_pull_cover);
        lv_obj_set_size(s_pull_cover, 466, 466);
        lv_obj_set_style_bg_color(s_pull_cover, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(s_pull_cover, LV_OPA_COVER, 0);   // what LVGL's cover check needs
        lv_obj_remove_flag(s_pull_cover, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(s_pull_cover, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_FLOATING);
        lv_obj_add_event_cb(s_pull_cover, pull_cover_gone_cb, LV_EVENT_DELETE, NULL);
    } else if (lv_obj_get_parent(s_pull_cover) != scr) {
        lv_obj_set_parent(s_pull_cover, scr);
    }
    lv_obj_set_pos(s_pull_cover, 0, 0);
    lv_obj_set_style_translate_y(s_pull_cover, pic ? lv_obj_get_style_translate_y(s_pull_img, 0) : 0, 0);
    if (lv_obj_has_flag(s_pull_cover, LV_OBJ_FLAG_HIDDEN) || lv_obj_get_index(s_pull_cover) != (int32_t)lv_obj_get_child_count(scr) - 1) {
        lv_obj_move_foreground(s_pull_cover);   // over all of home's screen (the top layer stays over it)
        lv_obj_remove_flag(s_pull_cover, LV_OBJ_FLAG_HIDDEN);
    }
}
void watch_backdrop_lift(void)   // LVGL task (nav: Messages or an app coming in)
{
    backdrop_on_screen(false);
    if (s_pull_cover && !s_pull_px) lv_obj_add_flag(s_pull_cover, LV_OBJ_FLAG_HIDDEN);
}

// Let go to open and this near its place, the page is all there to see: a touch lands it at once and counts as on it (31 Dec: the
// spring's last few px and 250 ms more took a first tap on a card for nothing)
#define PULL_NEAR 24
static bool pull_lands(void) { return s_pulling && !s_going && s_sw_y > -PULL_NEAR && gp_spring_running(&s_sw_y); }
static void pull_press_cb(lv_event_t *e)   // on its picture: the live page takes its place, and this same touch begins again there
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (!in || !watch_pull_land()) return;
    lv_indev_reset(in, NULL);
    in->state = LV_INDEV_STATE_RELEASED;   // else the next read finds the row but never tells it that it's pressed (lv_indev.c indev_proc_press)
}

static void sw_apply(void *o, int32_t v)
{
    (void)o;
    s_sw_y = v;
    if (s_pull_px) {
        lv_obj_set_style_translate_y(s_pull_img, v & ~1, 0);   // the picture moves; the live parts follow, hidden
        lv_obj_set_flag(s_pull_img, LV_OBJ_FLAG_CLICKABLE, pull_lands());   // (else a touch is home's, as before)
    }
    lv_obj_t *r = view_root();
    if (r) lv_obj_set_style_translate_y(r, v & ~1, 0);
    if (s_view == W_LIST && s_list_strip) lv_obj_set_style_translate_y(s_list_strip, v & ~1, 0);
    if (s_view == W_LIST && s_stack_bg && !lv_obj_has_flag(s_stack_bg, LV_OBJ_FLAG_HIDDEN))
        lv_obj_set_style_translate_y(s_stack_bg, v & ~1, 0);
    pull_cover_sync();
}
// The swipe up (and the idle close) lifts one picture too, the pal held under it, as the pull does
// (GF, 19 Dec: the close at 12.8 fps; the pal was let go as the list lifted and decoded under it)
static void close_lift_begin(void)
{
    ac_other_hide();
    ui_grow_drop();   // a pressed row is itself again in the picture that leaves
    now_scroll_settle();
    if (!ui_meas_busy()) ui_meas_begin(s_list_page == P_NOW ? "now close" : "alerts close");   // the swipe up or the idle close (tear meter, 27 Dec)
    sprites_hold(SPRITES_HOLD_PULL, true);
    if (s_pull_px) return;
    float y = s_sw_y;
    int64_t t0 = esp_timer_get_time();
    sw_apply(NULL, 0);   // in place (as scrolled) for its picture
    bool pic = pull_pic_take();
    use_log("%s lift: picture %s in %d ms (%d pieces), scrolled %d", page_name(), pic ? "made" : "none", (int)((esp_timer_get_time() - t0) / 1000),
            s_pull_n, s_list ? (int)lv_obj_get_scroll_y(s_list) : 0);
    sw_apply(NULL, (int32_t)y);
}
static void close_lift_end(bool back)
{
    pull_pic_drop(back);
    if (back) pull_cover_sync();
    sprites_hold(SPRITES_HOLD_PULL, false);
}
static void push_begin(void)   // its last moment at rest: one picture of it, as when it closes
{
    s_going = true;
    close_lift_begin();
    ui_meas_begin("alert push");   // the slide into Messages, as a real-use fps line
}
static void push_under(int32_t x)   // the alerts move off to the left as Messages comes in
{
    backdrop_on_screen(false);   // Messages is on the screen: under the top layer's gradient, as before
    if (s_list) lv_obj_set_style_translate_x(s_list, x, 0);
    if (s_list_strip) lv_obj_set_style_translate_x(s_list_strip, x, 0);
    if (s_stack_bg) lv_obj_set_style_translate_x(s_stack_bg, x, 0);
    if (s_pull_img) lv_obj_set_style_translate_x(s_pull_img, x, 0);
    // its black twin stays where it is, whole, under Messages' picture: going along it covered half of every strip, and home's
    // screen was drawn in full under both pictures (31 Dec: 34 ms a frame)
}
static void push_done(void)
{
    ui_meas_end("alert push");
    close_lift_end(false);
    close_all();
    push_under(0);
}
static void sw_done_close(void *o)
{
    (void)o;
    ui_meas_end_as(s_list_page == P_NOW ? "now close" : "alerts close", "away", NULL);
    ac_end("closed", false);
    close_lift_end(false);
    lv_obj_t *r = view_root();
    ESP_LOGI(TAG, "swiped away: home");
    if (!s_close_why) s_close_why = "swipe up";
    close_all();
    if (r) lv_obj_set_style_translate_y(r, 0, 0);
    if (s_list_strip) lv_obj_set_style_translate_y(s_list_strip, 0, 0);
    s_sw_y = 0;
}
static void sw_done_back(void *o)
{
    (void)o;
    ui_meas_end_as(s_list_page == P_NOW ? "now close" : "alerts close", "back", NULL);
    close_lift_end(true);   // the live list again, scrollable
    if (s_view == W_LIST) avatar_cover(true);   // nothing to show underneath again
}
// The pull down from home (19 Dec): the list comes in from the
// top under the finger, home still showing below it, and springs open or back on the let-go, the
// way the drawer comes up. Measured as "alerts pull" (ui_meas, battery.log).
static void pull_done_open(void *o)
{
    (void)o;
    s_pulling = false;
    pull_pic_drop(true);   // settled: the live list, scrollable and tappable
    pull_cover_sync();
    sprites_hold(SPRITES_HOLD_PULL, false);
    if (s_view == W_LIST) avatar_cover(true);   // nothing to draw under it now
    ui_meas_end_as("now pull", "open", NULL);   // the tear line says which way (27 Dec)
    nav_open_log_end(NAV_OPEN_NOW, true);
    now_opened();
}
bool watch_pull_land(void)
{
    if (!pull_lands()) return false;
    gp_spring_stop(&s_sw_y);
    sw_apply(NULL, 0);
    pull_done_open(NULL);
    return true;
}
static void pull_done_close(void *o)
{
    (void)o;
    s_pulling = false;
    s_pull_quiet_until = now_ms() + 250;
    sprites_hold(SPRITES_HOLD_PULL, false);
    ui_meas_end_as("now pull", "back", NULL);   // the tear line says which way (27 Dec)
    nav_open_log_end(NAV_OPEN_NOW, false);   // back up: no open line
    pull_pic_drop(false);
    close_all();
    if (s_list) lv_obj_set_style_translate_y(s_list, 0, 0);
    if (s_list_strip) lv_obj_set_style_translate_y(s_list_strip, 0, 0);
    s_sw_y = 0;
    ui_meas_end("now pull");
}
static uint32_t fnv(uint32_t h, const char *t) { while (t && *t) { h ^= (uint8_t)*t++; h *= 16777619u; } return h * 16777619u; }
static uint32_t alerts_sig(void)   // what the Alerts page would show: the alerts' text, their age labels, the count
{
    uint32_t h = 2166136261u;
    char age[24];
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (int i = 0; i < s_d.n; i++) {
        const witem_t *w = &s_d.items[i];
        h = fnv(fnv(fnv(fnv(fnv(h, w->id), w->title), w->question), w->source), w->type);
        h = fnv(h, alert_age(w->age, w->at, age, sizeof(age)));
    }
    h ^= (uint32_t)s_d.n;
    h ^= (uint32_t)(s_d.count > 1) << 30;   // the "Clear all" pill
    h ^= (uint32_t)ac_on() << 31;            // the Undo
    xSemaphoreGive(s_mu);
    return h;
}
// Nothing is made ahead on home, nor kept after a close (29 Dec): a pull makes Now, which is small. What may be freed
// for something big is the frame blocks' pool
void watch_warm_free(void)
{
    bsp_display_lock(-1);
    bigbuf_trim_all();
    if (live_busy()) nav_talk_give();   // a talk starts, or runs short: what nothing shows then (31 Dec)
    bsp_display_unlock();
}

void watch_pull_begin(void)   // LVGL task
{
    watch_close_now("pulled again");   // one still leaving, or springing back up
    nav_open_log_begin(NAV_OPEN_NOW);   // "open now: ..." once it settles open (pull_done_open)
    s_pulling = true;
    // the pal under the pull holds its frame (as under the Apps drawer's drag): decoding it behind the moving
    // sheet made every frame 45-55 ms instead of ~12 (19 Dec)
    sprites_hold(SPRITES_HOLD_PULL, true);
    int64_t t0 = esp_timer_get_time(), t1 = t0, t2 = t0;
    ui_status_hold(UI_STATUS_HOLD_NOW, true);   // Now has the battery itself
    now_opening();
    nav_chat_bands_take();   // the gradient first (freed while the sheet was shut: 27 Dec), before the page
    int64_t tg = esp_timer_get_time();
    list_open(P_NOW);
    t1 = esp_timer_get_time();
    sw_apply(NULL, 0);   // in place for its picture
    bool pic = pull_pic_take();
    t2 = esp_timer_get_time();
    // the wait is its own line, and the fps line is the movement alone (28 Dec: ~0.2 s of building read as 22-26 fps)
    use_log("now pull wait: %d ms before it moves (gradient %d, page %d, picture %d)", (int)((esp_timer_get_time() - t0) / 1000),
            (int)((tg - t0) / 1000), (int)((t1 - tg) / 1000), (int)((t2 - t1) / 1000));
    ui_meas_begin("now pull");
    sw_apply(NULL, -466);   // just above the screen, then follows the finger
    use_log("now pull begins: backdrop %s, %s, PSRAM free %u largest %u KB", (pic ? s_pull_live[0] : over_gradient()) ? "gradient" : "black",
            pic ? (s_pull_n > 1 ? "one picture in bands" : "one picture") : "live (no room for its picture)",
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    nav_open_log_warm(NAV_OPEN_NOW, false);
    mem_note("now pull begins");
}
void watch_pull_move(int dy)
{
    if (!s_pulling) return;
    sw_apply(NULL, watch_pull_y(dy));
}
void watch_pull_end(bool open, float v)   // v: px/ms, + = finger down
{
    if (!s_pulling) return;
    // the Apps drawer's own settle (19 Dec: as smooth as the drawer): its capped flick and spring
    if (v > DRAG_SHEET_VMAX) v = DRAG_SHEET_VMAX;
    if (v < -DRAG_SHEET_VMAX) v = -DRAG_SHEET_VMAX;
    s_going = !open;
    gp_spring(&s_sw_y, sw_apply, open ? pull_done_open : pull_done_close, s_sw_y, open ? 0 : -466, v,
              DRAG_SHEET_RESPONSE, DRAG_SHEET_DAMPING);
}
// a minute untouched (nav's shared idle rule, 11 Dec): it swipes itself away
static void sheet_end(bool gone, float v);
static void idle_close_run(void *u)
{
    const char *why = u;
    // The talk button calls it from the main loop: it draws the page's picture, and two tasks drawing at once wait for each
    // other for good (30 Dec: Now open, the button pressed, 20 s still and a restart)
    bsp_display_lock(-1);
    if (s_pulling) watch_pull_end(false, 0);   // still under the finger: back up, and the finger has nothing more
    else if (s_sheet_drag) sheet_end(true, 0);
    else if (s_view != W_NONE && !s_going) {
        s_going = true;
        ESP_LOGI(TAG, "%s: %s closes itself", why, page_name());
        s_close_why = why;
        close_lift_begin();
        avatar_cover(false);
        gp_spring(&s_sw_y, sw_apply, sw_done_close, 0, s_list_page == P_NOW ? -466 : 466, 0, 0.40f, 0.90f);
        gp_spring_leaves(&s_sw_y);
    }
    bsp_display_unlock();
}
void watch_idle_close(const char *why) { nav_on_screen_task(idle_close_run, (void *)why); }   // the talk button's too: not on the loop's stack
// the screen going to rest: Alerts closes at once (no lift), so the pal rests as before; awake and untouched,
// Alerts stays open (it's out of the 60 s idle close, nav.c screens_open)
void watch_rest_close(void) { watch_close_now("rest"); }
void watch_close_now(const char *why)   // at once: also as a video opened from Alerts folds into Messages
{
    bsp_display_lock(-1);
    if (s_view != W_NONE) {
        if (s_pulling) { s_pulling = false; ui_meas_end_as("now pull", "back", NULL); nav_open_log_end(NAV_OPEN_NOW, false); }
        s_sheet_drag = false;
        gp_spring_stop(&s_sw_y);
        close_lift_end(false);
        s_close_why = why;
        close_all();
        lv_obj_t *r = view_root();
        if (r) lv_obj_set_style_translate_y(r, 0, 0);
        if (s_list_strip) lv_obj_set_style_translate_y(s_list_strip, 0, 0);
        s_sw_y = 0;
    }
    bsp_display_unlock();
}
// The finger on an open list (ui_sheet_pull, shared with the camera player): Now, the top sheet, is pushed up from
// anywhere on it; Alerts and Watching, bottom sheets, are pulled down from their list's top. The list scrolls first.
static bool sheet_can(bool now)
{
    return s_view == W_LIST && s_list && !s_pulling && (s_list_page == P_NOW) == now && !cam_alert_showing();
}
static bool now_can(lv_point_t p0) { (void)p0; return sheet_can(true) && !nav_bright_held() && now_scroll_end(); }
static bool app_can(lv_point_t p0) { (void)p0; return sheet_can(false) && lv_obj_get_scroll_y(s_list) <= 0; }
static void sheet_begin(void)
{
    s_sheet_drag = true;
    if (screen_pass_running())   // which way a pass's drag went: the list or the lift
        use_log("as lift: list scroll_bottom %d, top %d, %d children", (int)lv_obj_get_scroll_bottom(s_list),
                (int)lv_obj_get_scroll_top(s_list), (int)lv_obj_get_child_count(s_list));
    gp_spring_stop(&s_sw_y);
    close_lift_begin();    // one picture lifts, the pal held under it
    avatar_cover(false);   // the pal shows underneath as the page lifts
}
static void sheet_move(int32_t y) { if (s_view != W_NONE && s_sheet_drag) sw_apply(NULL, y); }   // closed meanwhile: left alone
static void sheet_end(bool gone, float v)
{
    bool ours = s_sheet_drag && s_view != W_NONE;
    s_sheet_drag = false;
    if (!ours) return;
    s_going = gone;
    bool up = s_list_page == P_NOW;
    if (gone && !up) s_close_why = "pull down";
    gp_spring(&s_sw_y, sw_apply, gone ? sw_done_close : sw_done_back, s_sw_y, gone ? (up ? -466 : 466) : 0, v,
              UI_SHEET_RESPONSE, UI_SHEET_DAMPING);
    if (gone) gp_spring_leaves(&s_sw_y);
}
static const ui_sheet_pull_t NOW_PULL = { UI_SHEET_UP, 3, now_can, sheet_begin, sheet_move, sheet_end,
    20 };   // 30 Dec: a finger resting on a row wandered some 16 px, and home showed as a strip under the page for 7 s
static const ui_sheet_pull_t APP_PULL = { UI_SHEET_DOWN, 2, app_can, sheet_begin, sheet_move, sheet_end };   // past half, as every app

float watch_sheet_at(void) { return s_view == W_NONE ? 0 : 1.0f - LV_ABS(s_sw_y) / 466.0f; }
bool watch_sheet_loose(void) { return s_view == W_LIST && (s_pulling || s_sheet_drag || s_sw_y) && !gp_spring_running(&s_sw_y); }
bool watch_sheet_moving(void) { return s_pulling || s_sheet_drag || gp_spring_running(&s_sw_y); }
void watch_sheet_finish(bool open)
{
    if (s_pulling) { watch_pull_end(open, 0); return; }
    if (!s_sheet_drag) close_lift_begin();
    s_sheet_drag = true;
    sheet_end(!open, 0);
}
void watch_give_way(const char *why) { if (s_view != W_NONE && !s_going) watch_close_now(why); }

// Why Alerts closed, one line each (20 Dec):
// the gesture, the swipe up, a talk press, the rest; anything else names its caller's address.
static void close_all(void)
{
    ac_other_hide();
    ac_end("closed", false);
    bool was = s_view == W_LIST, now = s_list_page == P_NOW;
    s_going = false;
    if (was && s_list_page >= P_ALERTS) use_log("%s close: %s (%p)", page_name(), s_close_why ? s_close_why : "other", __builtin_return_address(0));
    s_close_why = NULL;
    split_emit();   // the scroll split's lines, if Alerts closes before the list is still
    cards_unbake();   // the words' pictures back to PSRAM: held only while Alerts is open
    pull_pic_drop(false);   // never left on screen by a close from elsewhere
    stack_backdrop_off();
    hide(s_list, true);
    if (s_list_strip) hide(s_list_strip, true);
    if (s_view == W_LIST) avatar_cover(false);
    if (s_view != W_NONE) s_closed_ms = now_ms();
    s_view = W_NONE;
    pull_cover_sync();   // home draws again
    if (!was || s_list_page < P_ALERTS) return;
    // nothing of it stays on home: its rows go (29 Dec)
    rest_free();
    lv_obj_clean(s_list);
    s_cd.c = NULL;
    s_card_busy = false;
    s_list_stale = true;
    s_filled_page = -1;
    if (now) { now_closed(); ui_status_hold(UI_STATUS_HOLD_NOW, false); }
    mem_note(now ? "now closed" : "alerts closed");
}

// Closed, and nav.c's sweep (apps_free) is about to delete the list, or has: Now's, Alerts' and Watching's one sheet. What stays is
// data: the alerts and their count, the clear still to send, the place a tap waits to open. The next open makes it as the first did.
bool watch_sheet_busy(void) { return s_view != W_NONE || s_pulling || s_sheet_drag || s_pull_px || s_dt_timer; }
void watch_freed(void)
{
    rest_free();
    cards_unbake();        // (no word's picture is held after a close: here for the timer's sake)
    if (s_bake_t) lv_timer_delete(s_bake_t);
    lv_display_remove_event_cb_with_user_data(lv_display_get_default(), rest_refr_cb, NULL);   // (list_open adds it again)
    lv_obj_t *own[] = { s_list_strip, s_stack_bg, s_under, s_ac_other, s_pull_img, s_pull_cover };   // beside the list, on the top layer or home's screen
    for (int i = 0; i < (int)(sizeof(own) / sizeof(own[0])); i++) if (own[i]) lv_obj_delete(own[i]);
    GONE(s_list); GONE(s_list_strip); GONE(s_stack_bg); GONE(s_under); GONE(s_under_in); GONE(s_ac_other); GONE(s_ac_other_l); GONE(s_ac_all);
    GONE(s_pull_img); GONE(s_pull_cover); GONE(s_bake_t); GONE(s_baked); GONE(s_rest_slot); GONE(s_cd); GONE(s_dt_card);
    s_ac_other_until = 0;
    s_card_busy = false;
    s_sw_y = 0;            // where the deleted list was; a new one starts at rest
    s_list_stale = true;   // the next open fills it
    s_filled_page = -1;
}

static const char *page_name(void) { return s_list_page == P_NOW ? "now" : s_list_page == P_ALERTS ? "alerts" : "watching"; }

// ------------------------------------------------------------------ Now's side of the alerts (now.c)
static int64_t item_at(const witem_t *w) { return w->at > 1700000000 ? w->at : time(NULL) - (int64_t)w->age * 60; }   // (as alert_age has it)
static void now_words(const witem_t *w, now_alert_t *a)   // s_mu held: a line's two
{
    const char *title;
    memset(a, 0, sizeof(*a));
    strlcpy(a->id, w->id, sizeof(a->id));
    a->at = item_at(w);
    strlcpy(a->type, w->type, sizeof(a->type));
    strlcpy(a->source, w->source, sizeof(a->source));
    if (card_two(w, &title)) {
        strlcpy(a->title, title, sizeof(a->title));
        strlcpy(a->sub, w->question, sizeof(a->sub));
    } else {
        char age[24];
        strlcpy(a->title, w->question, sizeof(a->title));
        strlcpy(a->sub, alert_age(w->age, w->at, age, sizeof(age)), sizeof(a->sub));
    }
}
bool watch_newest_alert(now_alert_t *a)
{
    int k = -1;
    if (!s_mu) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (int i = 0; i < s_d.n && !ac_on(); i++) if (k < 0 || item_at(&s_d.items[i]) > item_at(&s_d.items[k])) k = i;
    if (k >= 0) now_words(&s_d.items[k], a);
    xSemaphoreGive(s_mu);
    return k >= 0;
}
lv_obj_t *watch_now_tile(lv_obj_t *parent, const now_alert_t *a)
{
    lv_obj_t *t = box(parent, 48, 48, 14, alert_colour(a->type));
    lv_obj_center(alert_icon_in(t, a->type, a->source, 0xFFFFFF));
    return t;
}
bool watch_push_messages(const char *card)
{
    if (s_view == W_NONE) return false;
    return nav_chat_push(push_begin, push_under, push_done, card);
}
static volatile int s_bar_tap;   // home's bar was tapped (LVGL's task); acted on in watch_tick
static void bar_tapped(int what) { if (what != UI_BAR_NOTHING) s_bar_tap = what; }
static void bar_tap_tick(void)   // display lock held
{
    int what = s_bar_tap;
    s_bar_tap = 0;
    if (!what || !nav_on_home() || s_view != W_NONE || talk_busy() || live_busy()) return;
    if (what == UI_BAR_MUSIC) nav_open_music_locked();
    else watch_open_now();
}
bool watch_home_quiet(void)
{
    bsp_display_lock(-1);
    bool q = !ui_finger_down() && !list_moving() && !s_sheet_drag && (nav_on_home() ? s_view == W_NONE || watch_now_up() : false);
    bsp_display_unlock();
    return q;
}
void watch_open_now(void)   // as a quick pull (LVGL's lock held): the bar's tap, /api/show "now"
{
    if (s_view != W_NONE || s_pulling) return;
    watch_pull_begin();
    watch_pull_end(true, 1.0f);
}

// ------------------------------------------------------------------ tick
void watch_tick(void)
{
    static int shown_count = -1;
    if (s_mu) ac_save();
    bsp_display_lock(-1);
    if (aclear_due(&s_ac, now_ms(), s_view == W_LIST && s_list_page == 3, talk_busy() || live_busy(), app_screen_awake()))
        ac_end("its time is over", false);
    ac_other_tick();
    bool fresh = s_d.fresh;
    s_d.fresh = false;
    if (fresh) nav_chat_reminders_gone(watch_reminder_up);
    bsp_display_unlock();
    camplay_tick();   // takes the lock itself
    bsp_display_lock(-1);
    int n = s_d.count;
    if (n != shown_count) {
        if (s_tile_badge_n) lv_label_set_text_fmt(s_tile_badge_n, "%d", n > 99 ? 99 : n);
        if (shown_count >= 0) ESP_LOGI(TAG, "%d waiting on you", n);
        shown_count = n;
    }
    bool home_free = nav_on_home() && s_view == W_NONE;
    // UI v2: the status pill on every screen carries the count and opens Alerts (19 Dec)
    ui_status_pill(true);
    // bare on home, grey elsewhere. Alerts comes down over home, so the pill keeps home's look and
    // place through the pull, open, close and spring-back (20 Dec: on a pull and push back up it
    // dropped 5 px to the grey place as Alerts came, and jumped back up as it went)
    ui_status_home(nav_on_home() && (s_view == W_NONE || s_list_page == P_NOW));   // Alerts and Watching: an app's
    ui_status_home_tap(bar_tapped);
    bar_tap_tick();
    ui_status_time(!home_free);   // its big clock: no second time in the strip
    saved_tick_poll();   // the saved tick, once a turn's voice is done (22 Dec)
    home_mic_tick();   // the home mic (19 Dec): every home, a tap is a talk press
    hide(s_tile_badge, n == 0);
    if (fresh && s_list_page == 3 && list_same(3)) fresh = false;   // a poll with nothing new for Alerts
    if (fresh && s_view != W_LIST) s_list_stale = true;   // built again at the next open, not before
    if (fresh && s_view == W_LIST && s_list_page == P_NOW) fresh = false;   // (now_changed, below, says if it's on it)
    if (fresh && s_view == W_LIST && !s_card_busy && !s_pulling && !ac_on()) list_fill();
    else if (fresh && s_view == W_LIST) s_d.fresh = true;   // after the card under the finger settles
    if (s_view == W_LIST && s_list_page == P_NOW && !watch_list_moving() && !s_pull_px && !ui_finger_down() && now_changed()) list_fill();
    bsp_display_unlock();
    // new alerts go into Messages while it's open (after the badge opened it, or
    // when one arrives while you're in it)
    if (*s_prop_pending && nav_chat_settled() && !talk_busy() && nav_chat_alert(s_prop_pending, "", "Cancel", "Watch it")) {
        ESP_LOGI(TAG, "watch %s: Cancel / Watch it shown", s_prop_pending);
        s_prop_pending[0] = 0;
    }
    if (nav_chat_settled() && !*s_prop_pending) post_alerts();
    cam_card_tick();
}

void watch_init(void)
{
    if (!s_d.every) {
        s_d.mail = s_d.todo = s_d.drafts_on = true;
        s_d.every = 15;
        s_d.last_check = -1;
    }
#if CONFIG_PUFFS_MILESTONE >= 5
    if (s_q) return;
    s_mu = xSemaphoreCreateMutex();
    cam_own_init();
    nvs_handle_t h;
    if (nvs_open("puffs", NVS_READONLY, &h) == ESP_OK) {   // a clear the Mac hadn't taken before the restart
        if (nvs_get_i64(h, "alerts_clr", &s_ac_nvs) == ESP_OK) s_ac.pending = s_ac_want = s_ac_nvs;
        nvs_close(h);
    }
    s_q = xQueueCreate(6, sizeof(job_t));
    camplay_set_wake(wake_worker);
    camplay_set_yield(clip_yield);
    xTaskCreatePinnedToCoreWithCaps(worker, "watch", 8192, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM);
#endif
}
