// mailcal.h: the kit, Fastmail over HTTPS, the tools. Never in a log line: a word, a name, an address or a sign-in
#include "chores.h"
#include "mailcal.h"
#if CONFIG_PUFFS_LIVE_VOICE
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "cJSON.h"
#include "draw.h"
#include "draw_logic.h"
#include "esp_attr.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "gallery.h"
#include "gallery_talk.h"
#include "live.h"
#include "live_kit_logic.h"
#include "mac_status.h"
#include "mailcal_logic.h"
#include "mbedtls/base64.h"
#include "mycal.h"
#include "nav.h"
#include "nvs.h"
#include "ready_place.h"
#include "ready_logic.h"
#include "sync.h"
#include "talk.h"
#include "use_log.h"
#include "wallclock.h"

#define NS         "mailkit"             // NVS: "kit" (the JSON as the Mac sent it), "cals" (the ones Puffs found itself), "day" and "sent" (today's pictures)
#define HOURLY_MS  (60 * 60 * 1000LL)
#define RETRY_MS   60000
#define NET_MS     8000
#define SAVE_MS    3000
#define SEARCH_BUF (24 * 1024)
#define DRAFT_BUF  (48 * 1024)           // MC_DRAFT_ASK bytes, twice (plain and with looks), as JSON
#define LOOK_GAP   1500                  // between two looks for what a lost answer left
#define LOOK_BUF   (64 * 1024)           // a PROPFIND of the calendars, ~1 KB each
#define LOOK_STILL 3000
#define READ_BUF   (128 * 1024)          // a body of MC_BODY_ASK bytes as JSON
#define SET_BUF    (8 * 1024)
#define AGAIN_MS   120000                // the same picture to the same person this soon: a repeat of one ask

static SemaphoreHandle_t s_mu, s_counted;
static EXT_RAM_BSS_ATTR mc_kit_t s_kit;                  // s_mu
static EXT_RAM_BSS_ATTR char s_raw[MC_KIT_MAX + 1];      // s_mu: for flash
static atomic_bool s_have, s_save, s_erase, s_count_due, s_task_on, s_look, s_cals_due;
static bool s_found;                                     // s_mu: s_kit's calendars are the ones Puffs found itself
static EXT_RAM_BSS_ATTR char s_cals_text[MC_CALS_TEXT];  // the main task's
static int s_day, s_sent;                                // s_mu
static int64_t s_ask_at;                                 // the main task's
static EXT_RAM_BSS_ATTR mc_hits_t s_hits;                // the tools task's, as all below
static int s_drafts;                                     // saved in this call
static atomic_bool s_new_call, s_strangers, s_private;
static EXT_RAM_BSS_ATTR mc_drs_t s_dr;                   // the drafts by number
static EXT_RAM_BSS_ATTR bool s_old_told;                 // said once a talk: the version before is still there
static EXT_RAM_BSS_ATTR struct { char mark[80]; int number; } s_lost;   // a change whose answer never came: looked for before the next
static mc_asked_t s_ask_change;                          // "shall I change it?" was asked for then
static int s_ask_number;
static atomic_int s_read_at;                             // others' words were read then (ms up): what follows waits for their next turn
static struct { uint32_t id; char address[100]; int64_t at; bool sure; } s_mailed;
static gt_count_t s_pic_how;   // how the last picture went, for the talk's line (gallery_talk.c)

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void *ps(size_t n) { return heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM); }
static void lock(void) { xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }
static void wipe(void *p, size_t n) { if (p) { memset(p, 0, n); heap_caps_free(p); } }

// ---------------------------------------------------------------- the kit
void mailcal_init(void)
{
    s_mu = xSemaphoreCreateMutex();
    s_counted = xSemaphoreCreateBinary();
    nvs_handle_t h;
    if (!s_mu || !s_counted || nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t n = sizeof(s_raw);
    int32_t day = 0, sent = 0;
    if (nvs_get_str(h, "kit", s_raw, &n) == ESP_OK) atomic_store(&s_have, mc_kit_read(&s_kit, s_raw));
    memset(s_raw, 0, sizeof(s_raw));
    n = sizeof(s_cals_text);
    if (nvs_get_str(h, "cals", s_cals_text, &n) == ESP_OK) s_found = mc_cals_read(&s_kit, s_cals_text);
    nvs_get_i32(h, "day", &day);
    nvs_get_i32(h, "sent", &sent);
    s_day = day;
    s_sent = sent;
    nvs_close(h);
}
bool mailcal_ready(void) { return atomic_load(&s_have); }

static void kit_ask(void)   // at home, from the Mac, sealed (as live_kit.c). 410: the Mac was told to forget, so Puffs does too
{
    char url[192], have[sizeof(s_kit.v)];
    lock();
    strlcpy(have, s_kit.v, sizeof(have));
    unlock();
    snprintf(url, sizeof(url), "%s/mail/kit?have=%s", sync_bridge_url(), have);
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = 5000, .buffer_size = 2048 };
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    char *b = ps(MC_KIT_MAX + 1);
    mc_kit_t *got = ps(sizeof(*got));
    sync_seal_t *seal = NULL;
    int status = 0, n = 0, k;
    bool reached = false;
    if (c && b && got) {
        sync_http_auth(c, HTTP_METHOD_GET, url, false, &seal);
        reached = seal && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0;
        if (reached) status = esp_http_client_get_status_code(c);
        if (reached && (status == 200 || status == 410)) {
            while (n < MC_KIT_MAX && (k = sync_http_read(c, seal, b + n, MC_KIT_MAX - n)) > 0) n += k;
            reached = sync_http_complete(seal);
        }
        bool good = reached && status == 200 && mc_kit_read(got, b);
        kit_act_t a = kit_reply(status, reached, good);
        lock();
        if (a == KIT_STORE) {
            if (s_found && !mc_cals_keep(got, &s_kit)) { s_found = false; atomic_store(&s_cals_due, true); }   // the Mac has looked again since
            s_kit = *got;
            strlcpy(s_raw, b, sizeof(s_raw));
            atomic_store(&s_have, true);
            atomic_store(&s_save, true);
        } else if (a == KIT_ERASE) {
            memset(&s_kit, 0, sizeof(s_kit));
            memset(s_raw, 0, sizeof(s_raw));
            s_found = false;
            atomic_store(&s_save, false);
            if (atomic_exchange(&s_have, false)) atomic_store(&s_erase, true);
        }
        unlock();
        if (a == KIT_STORE || (a == KIT_ERASE && atomic_load(&s_erase)) || (reached && status == 200 && !good))
            use_log("mail kit: %s", a == KIT_STORE ? "from the Mac, kept" : a == KIT_ERASE ? "erased, as on the Mac" : "not one Puffs can use");
    }
    wipe(b, MC_KIT_MAX + 1);
    wipe(got, sizeof(*got));
    if (c) esp_http_client_cleanup(c);
    sync_http_done(&seal);
}
static void look_again(void);
static void kit_task(void *arg)
{
    if (arg) look_again();
    else kit_ask();
    atomic_store(&s_task_on, false);
    chore_end();
    vTaskDeleteWithCaps(NULL);
}

static void flash_tick(void)
{
    static int64_t again_at;
    if (!(atomic_load(&s_save) || atomic_load(&s_erase) || atomic_load(&s_count_due) || atomic_load(&s_cals_due)) || now_ms() < again_at) return;
    if (!atomic_load(&s_erase) && !atomic_load(&s_count_due) && !nav_still()) return;   // the sign-in alone, which nobody waits for: a write to flash stops both cores, never while something moves (31 Dec)
    if (xSemaphoreTake(s_mu, 0) != pdTRUE) return;       // next time round: the main loop never waits
    nvs_handle_t h;
    esp_err_t e = nvs_open(NS, NVS_READWRITE, &h);
    if (e == ESP_OK) {
        bool count = atomic_load(&s_count_due), save = atomic_load(&s_save);
        if (atomic_load(&s_erase)) { nvs_erase_key(h, "kit"); nvs_erase_key(h, "cals"); }
        if (count) { e = nvs_set_i32(h, "day", s_day); if (e == ESP_OK) e = nvs_set_i32(h, "sent", s_sent); }
        if (e == ESP_OK) e = nvs_commit(h);
        if (count) { atomic_store(&s_count_due, false); if (e == ESP_OK) xSemaphoreGive(s_counted); }   // not written: the picture stays a draft
        if (e == ESP_OK) atomic_store(&s_erase, false);
        if (e == ESP_OK && !count && atomic_load(&s_cals_due)) {
            if (s_found && mc_cals_write(&s_kit, s_cals_text, sizeof(s_cals_text)) > 0) e = nvs_set_str(h, "cals", s_cals_text);
            else nvs_erase_key(h, "cals");
            if (e == ESP_OK) e = nvs_commit(h);
            if (e == ESP_OK) atomic_store(&s_cals_due, false);
        }
        if (save) {
            e = nvs_set_str(h, "kit", s_raw);
            if (e == ESP_OK) e = nvs_commit(h);
            nvs_stats_t st = { 0 };
            nvs_get_stats(NULL, &st);
            use_log("mail kit: %s, settings memory %u of %u free", e == ESP_OK ? "in flash" : esp_err_to_name(e), (unsigned)st.free_entries, (unsigned)st.total_entries);
            if (e == ESP_OK) { atomic_store(&s_save, false); memset(s_raw, 0, sizeof(s_raw)); }   // (else it works till a restart, and is tried again)
        }
        nvs_close(h);
    }
    unlock();
    if (e != ESP_OK) again_at = now_ms() + 10 * RETRY_MS;
    else again_at = 0;
}

void mailcal_tick(void)
{
    if (!s_mu) return;
    flash_tick();
    const bool look = atomic_load(&s_look);              // asked for: no Mac needed, and not a whole quiet time first
    if (!look && (now_ms() < s_ask_at || sync_away() || !mac_online())) return;
    if (atomic_load(&s_task_on) || !sync_connected() || live_busy() || talk_busy() || !chore_begin_after(look ? LOOK_STILL : CHORE_STILL_MS)) return;
    if (look) atomic_store(&s_look, false);
    else s_ask_at = now_ms() + (atomic_load(&s_have) ? HOURLY_MS : 5 * RETRY_MS);
    atomic_store(&s_task_on, true);
    if (xTaskCreateWithCaps(kit_task, "mailkit", 8192, (void *)(uintptr_t)look, 2, NULL, MALLOC_CAP_SPIRAM) != pdPASS) { atomic_store(&s_task_on, false); chore_end(); }
}

bool mailcal_look_again(void)
{
    if (!s_mu || !atomic_load(&s_have) || live_busy() || talk_busy()) return false;
    atomic_store(&s_look, true);
    return true;
}

void mailcal_call_begin(void)
{
    atomic_store(&s_strangers, false);
    atomic_store(&s_private, false);
    atomic_store(&s_read_at, (int)now_ms());
    atomic_store(&s_new_call, true);     // the numbers are the tools task's: it lets them go itself
}
void mailcal_strangers(void) { atomic_store(&s_strangers, true); atomic_store(&s_read_at, (int)now_ms()); }
bool mailcal_had_strangers(void) { return atomic_load(&s_strangers); }
bool mailcal_read_private(void) { return atomic_load(&s_private); }

// ---------------------------------------------------------------- HTTPS
typedef struct {
    const char *url, *auth, *type, *body;
    esp_http_client_method_t method;
    FILE *file;                                          // a picture, instead of body
    int file_n;
    char *out;                                           // the answer, whole...
    int cap;
    mc_cal_t *cal;                                       // ...or read as it comes
    bool idle;                                           // given up when a talk begins
    bool dav;                                            // XML, and what is right inside that folder
    const char *match;                                   // only if it is still that version
    char *etag;                                          // the version that came, ETAG bytes
} ask_t;
#define ETAG      120
#define NOT_ASKED 0                                      // nothing got there
#define UNSURE    (-1)                                   // all of it was sent and no whole answer came

static esp_err_t on_header(esp_http_client_event_t *e)
{
    const ask_t *a = e->user_data;
    if (e->event_id == HTTP_EVENT_ON_HEADER && a && a->etag && e->header_key && e->header_value && !strcasecmp(e->header_key, "ETag"))
        strlcpy(a->etag, strlen(e->header_value) < ETAG ? e->header_value : "", ETAG);
    return ESP_OK;
}
static int https(const ask_t *a)
{
    esp_http_client_config_t cfg = { .url = a->url, .method = a->method, .timeout_ms = NET_MS, .buffer_size = 2048, .buffer_size_tx = 2048,
                                     .crt_bundle_attach = esp_crt_bundle_attach, .disable_auto_redirect = true, .user_agent = "puffs",
                                     .event_handler = on_header, .user_data = (void *)a };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return NOT_ASKED;
    int n = a->file ? a->file_n : (int)strlen(a->body), sent = 0, k, in = 0, status = NOT_ASKED;
    esp_http_client_set_header(c, "Authorization", a->auth);
    esp_http_client_set_header(c, "Content-Type", a->type);
    esp_http_client_set_header(c, "Accept", a->cal || a->dav ? "application/xml" : a->etag ? "text/calendar" : "application/json");
    if (a->match) esp_http_client_set_header(c, "If-Match", a->match);
    if (a->cal || a->dav) esp_http_client_set_header(c, "Depth", "1");
    char *b = ps(4096);
    if (b && esp_http_client_open(c, n) == ESP_OK) {
        if (a->file) {
            while (sent < n && (k = (int)fread(b, 1, draw_read_chunk(live_busy(), 4096), a->file)) > 0) {
                int off = 0, w;
                if (sent + k > n) k = n - sent;
                while (off < k && (w = esp_http_client_write(c, b + off, k - off)) > 0) off += w;
                if (off < k) break;
                sent += k;
                if (live_busy()) vTaskDelay(pdMS_TO_TICKS(draw_read_gap_ms(true)));   // the call's sound first
            }
        } else while (sent < n && (k = esp_http_client_write(c, a->body + sent, n - sent)) > 0) sent += k;
        if (sent == n) {
            status = UNSURE;
            if (esp_http_client_fetch_headers(c) >= 0) {
                int code = esp_http_client_get_status_code(c);
                if (a->cal) { while ((k = esp_http_client_read(c, b, 4096)) > 0 && !(a->idle && (live_busy() || talk_busy()))) mc_cal_feed(a->cal, b, k); }
                else {
                    while (in < a->cap - 1 && !(a->idle && (live_busy() || talk_busy())) && (k = esp_http_client_read(c, a->out + in, a->cap - 1 - in)) > 0) in += k;
                    a->out[in] = 0;
                }
                if (esp_http_client_is_complete_data_received(c)) status = code;
            }
        }
    }
    heap_caps_free(b);
    esp_http_client_cleanup(c);
    return status;
}
static const char *net_words(int status)   // what to say when Fastmail didn't do it
{
    return status == 401 || status == 403 ? "Fastmail refused Puffs' sign-in: it ended or was taken away. Tell them to run the Fastmail setup on the Mac again."
         : status == 429 || status >= 500 ? "Fastmail is busy or has a problem. Try again in a moment."
         : status > 0 ? "Fastmail sent an answer Puffs couldn't read. Try again." : "Fastmail didn't answer. Try again in a moment.";
}
// One JMAP request with the mail sign-in. body is freed. The status; out holds the answer
static int jmap(const mc_kit_t *k, char *body, char *out, int cap)
{
    if (!body) return NOT_ASKED;
    char auth[sizeof(k->token) + 8];
    snprintf(auth, sizeof(auth), "Bearer %s", k->token);
    ask_t a = { .url = MC_HOST_MAIL "/jmap/api/", .auth = auth, .type = "application/json", .body = body, .method = HTTP_METHOD_POST, .out = out, .cap = cap };
    out[0] = 0;
    int status = https(&a);
    memset(auth, 0, sizeof(auth));
    cJSON_free(body);
    return status;
}

// ---------------------------------------------------------------- the tools
static bool basic(const mc_kit_t *k, char *auth, size_t n)   // the calendar sign-in's header
{
    char plain[sizeof(k->user) + sizeof(k->pass) + 2], b64[260];
    size_t bn = 0;
    snprintf(plain, sizeof(plain), "%s:%s", k->user, k->pass);
    bool ok = mbedtls_base64_encode((unsigned char *)b64, sizeof(b64), &bn, (const unsigned char *)plain, strlen(plain)) == 0;
    if (ok) snprintf(auth, n, "Basic %s", b64);
    memset(plain, 0, sizeof(plain));
    memset(b64, 0, sizeof(b64));
    return ok;
}
// The calendars there are now, over the ones known (mc_cals_look). Anything short of a whole answer changes nothing
static void look_again(void)
{
    mc_kit_t *k = ps(sizeof(*k));
    mc_look_t *w = ps(sizeof(*w));
    char *b = ps(LOOK_BUF), home[200], url[sizeof(MC_HOST_CAL) + sizeof(home)], auth[272];
    int status = NOT_ASKED;
    bool ok = false;
    if (k && w && b) {
        lock(); *k = s_kit; unlock();
        if (mc_cals_home(k, home, sizeof(home)) && basic(k, auth, sizeof(auth))) {
            snprintf(url, sizeof(url), MC_HOST_CAL "%s", home);
            ask_t a = { .url = url, .auth = auth, .type = "application/xml; charset=utf-8", .body = MC_LOOK_ASK, .method = HTTP_METHOD_PROPFIND,
                        .out = b, .cap = LOOK_BUF, .idle = true, .dav = true };
            status = https(&a);
            memset(auth, 0, sizeof(auth));
        }
        ok = status == 207 && mc_cals_look(k, b, w);
        lock();
        if (ok && atomic_load(&s_have) && k->mac_cals == s_kit.mac_cals &&
            (k->cals != s_kit.cals || memcmp(k->cal, s_kit.cal, sizeof(k->cal)) || memcmp(k->ro, s_kit.ro, sizeof(k->ro)))) {
            mc_cals_keep(&s_kit, k);
            s_found = true;
            atomic_store(&s_cals_due, true);
        }
        unlock();
    }
    if (ok) use_log("calendars: looked again, %d found, %d new", w->found, w->fresh);
    else use_log("calendars: looked again, failed (%d)", status);
    wipe(k, sizeof(*k));
    wipe(b, LOOK_BUF);
    heap_caps_free(w);
}
// Every calendar into c. how many didn't answer; -1: no memory
static int cal_read(const mc_kit_t *k, mc_cal_t *c, int days, int64_t now, mcl_raw_t *longs, int most, nt_days_t *nt, int *status)
{
    const bool idle = longs || nt;                       // nobody waits for it: a talk goes first, and all of them or nothing
    int64_t from, to;
    char *body = ps(1400), auth[272];
    int failed = 0;
    bool ok = body && basic(k, auth, sizeof(auth));
    if (ok) {
        if (nt) nt_range(now, &from, &to);
        else mc_cal_range(now, days, &from, &to);
        mc_cal_start(c, from, to);
        if (longs) mc_cal_longs(c, longs, most, now);
        if (nt) mc_cal_days(c, nt);
        ok = (longs ? mc_cal_ask_more : mc_cal_ask)(body, 1400, from, to) > 0;
    }
    for (int i = 0; ok && i < k->cals; i++) {
        char url[sizeof(MC_HOST_CAL) + sizeof(k->cal[0])];
        snprintf(url, sizeof(url), MC_HOST_CAL "%s", k->cal[i]);
        ask_t a = { .url = url, .auth = auth, .type = "application/xml; charset=utf-8", .body = body, .method = HTTP_METHOD_REPORT, .cal = c, .idle = idle };
        int got = idle && (live_busy() || talk_busy()) ? NOT_ASKED : https(&a);
        mc_cal_end(c);
        if (got != 207) { failed++; *status = got; if (idle) break; if (got == 401) { failed = k->cals; break; } }
    }
    memset(auth, 0, sizeof(auth));
    heap_caps_free(body);
    return ok ? failed : -1;
}
int mailcal_longs(int days, int64_t now, mcl_raw_t *raw, int most)
{
    mc_kit_t *k = ps(sizeof(*k));
    mc_cal_t *c = ps(sizeof(*c));
    int n = -1, status = 0;
    if (k && c && s_mu) {
        lock(); *k = s_kit; unlock();
        const int failed = k->cals && k->user[0] ? cal_read(k, c, days, now, raw, most, NULL, &status) : -1;
        if (!failed) n = mc_cal_longs_n(c);
        else use_log("calendar: %d of %d didn't answer, last %d", failed, k->cals, status);
    }
    wipe(k, sizeof(*k));
    wipe(c, sizeof(*c));
    return n;
}
bool mailcal_days(int64_t now, nt_days_t *d)
{
    mc_kit_t *k = ps(sizeof(*k));
    mc_cal_t *c = ps(sizeof(*c));
    int failed = -1, status = 0;
    if (k && c && s_mu) {
        lock(); *k = s_kit; unlock();
        nt_start(d, now);
        if (k->cals && k->user[0]) failed = cal_read(k, c, 0, now, NULL, 0, d, &status);
        if (failed) use_log("calendar: its days not read, %d of %d didn't answer, last %d", failed, k->cals, status);
        else d->at = now;
    }
    wipe(k, sizeof(*k));
    wipe(c, sizeof(*c));
    return !failed;
}
static void calendar(const mc_kit_t *k, int days, char *text, size_t n)
{
    int64_t now = time(NULL), t0 = now_ms();
    mc_cal_t *c = ps(sizeof(*c));
    bool place = false;
    int status = 0, noticed = 0, failed = c ? cal_read(k, c, days, now, NULL, 0, NULL, &status) : -1;
    if (failed < 0) snprintf(text, n, "Not enough memory for the calendar right now.");
    else if (failed == k->cals) snprintf(text, n, "%s", net_words(status));
    else {
        nt_days_t *d = ps(sizeof(*d));                   // what Puffs noticed by itself, at the end: with room kept for it
        char *more = ps(NT_WORDS_MAX + RD_TELL_MAX);
        if (d && more && !failed && mycal_days(d)) { mc_cal_fresh(c, d); noticed = nt_words(d, now, more, NT_WORDS_MAX); if (noticed) place = ready_tell(d, now, more + strlen(more), RD_TELL_MAX) > 0; }
        const size_t k2 = more ? strlen(more) : 0;
        mc_cal_words(c, now, days, failed, text, n - k2);
        if (k2) strcat(text, more);
        wipe(d, sizeof(*d));
        wipe(more, NT_WORDS_MAX + RD_TELL_MAX);
    }
    use_log("mail: calendar, %d of %d answered, %d events, %d not placed, %d noticed%s, last %d, %d ms", k->cals - failed, k->cals, c ? c->n : 0, c ? c->unplaced : 0, noticed, place ? " and its place" : "",
            status ? status : 207, (int)(now_ms() - t0));
    wipe(c, sizeof(*c));
}

static void search(const mc_kit_t *k, const char *query, int days, bool unread, char *text, size_t n)
{
    int64_t now = time(NULL), t0 = now_ms();
    char *b = ps(SEARCH_BUF);
    int status = b ? jmap(k, mc_search_body(k, query, days, unread, now), b, SEARCH_BUF) : 0;
    if (!b) snprintf(text, n, "Not enough memory to look at mail right now.");
    else if (status != 200 || !mc_search_words(b, &s_hits, now, text, n)) snprintf(text, n, "%s", net_words(status));
    use_log("mail: search %d, %d found, %d ms", status, s_hits.n, (int)(now_ms() - t0));
    wipe(b, SEARCH_BUF);
}

static void read_one(const mc_kit_t *k, int number, char *text, size_t n)
{
    if (number < 1 || number > s_hits.n) { snprintf(text, n, "There's no email by that number: use mail_search first, then its number."); return; }
    int64_t t0 = now_ms();
    char *b = ps(READ_BUF);
    int status = b ? jmap(k, mc_read_body(k, s_hits.id[number - 1]), b, READ_BUF) : 0;
    if (!b) snprintf(text, n, "Not enough memory to open that email right now.");
    else if (status == UNSURE && strlen(b) >= READ_BUF - 1) snprintf(text, n, "That email is too long to read on Puffs. It's in their mail app.");
    else if (status != 200 || !mc_read_words(b, text, n)) snprintf(text, n, "%s", net_words(status));
    use_log("mail: read %d, %d ms", status, (int)(now_ms() - t0));
    wipe(b, READ_BUF);
}

static void draft(const mc_kit_t *k, const char *to, const char *subject, const char *body, char *text, size_t n)
{
    char address[100], id[100];
    bool unknown;
    int number = 0;
    if (strlen(body) < 2) { snprintf(text, n, "Not saved: the draft has no text yet. Ask what it should say."); return; }
    mc_draft_to(k, &s_hits, to, address, sizeof(address), &unknown);
    char *b = ps(SET_BUF), *show = ps(4001);
    int status = b ? jmap(k, mc_draft_body(k, address, subject, body), b, SET_BUF) : 0;
    bool ok = status == 200 && mc_made_id(b, "e", id, sizeof(id));
    if (ok) {
        if (show) { mc_draft_show(address, subject, body, show, 4001); live_show_draft(show); }
        char num[90] = "";
        number = mc_draft_add(&s_dr, id);
        if (number) snprintf(num, sizeof(num), " It is draft %d: to change it, call draft_change with that number.", number);
        snprintf(text, n, "The draft is in their Fastmail Drafts and on their screen. Nothing was sent.%s%s%s",
                 !*address ? unknown ? " Puffs doesn't know that person's address: say they add it when they send it." : " It has no address yet." : "",
                 s_drafts++ ? " The earlier draft of this call is still there too: Puffs never deletes mail." : "", num);
    } else snprintf(text, n, "%s %s", status == UNSURE ? "It isn't certain the draft was saved." : "The draft wasn't saved.", net_words(status));
    use_log("mail: draft %d, %s", status, ok ? "saved" : "not saved");
    wipe(b, SET_BUF);
    wipe(show, 4001);
}

// ---- changing one
// Their own words, which come a moment after GPT acts on them: waited for a little, and then for the rest of the sentence
static bool they_said(bool (*ok)(const char *w, unsigned turn, int64_t began))
{
    static EXT_RAM_BSS_ATTR char w[1024];
    int had = 0;
    for (int i = 0; i < 10; i++) {
        int64_t at = 0;
        const unsigned turn = live_your_turn(w, sizeof(w), &at);
        had = ok(w, turn, at) ? had + 1 : 0;
        if (had == 3) return true;
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    return false;
}
// They ask for a change, in a turn that began after the last mail, event or page was read; or say yes to Puffs' question, in the next one
static bool wants_change(const char *w, unsigned turn, int64_t began)
{
    const bool fresh = began && (int32_t)((uint32_t)began - (uint32_t)atomic_load(&s_read_at)) > 0;
    return (fresh && mc_says_change(w)) || (mc_later_turn(&s_ask_change, turn, began) && (mc_says_yes(w) || mc_says_change(w)));
}
static void ask_first(mc_asked_t *a)
{
    static EXT_RAM_BSS_ATTR char w[8];
    int64_t at;
    a->turn = live_your_turn(w, sizeof(w), &at);
    a->at = now_ms();
}
static void drafts(const mc_kit_t *k, const char *query, int number, char *text, size_t n)
{
    if (number && (number < 0 || number > s_dr.n)) { snprintf(text, n, "There's no draft by that number: call drafts with 0 first, then its number."); return; }
    if (number && s_dr.d[number - 1].by) number = s_dr.d[number - 1].by;   // replaced in this talk: the newest
    int64_t t0 = now_ms();
    const int cap = DRAFT_BUF;                           // (a list can hold many versions of one too)
    char *b = ps(cap);
    bool ask = false;
    int status = b ? jmap(k, number ? mc_draft_get(k, s_dr.d[number - 1].id, true) : mc_drafts_body(k, &s_dr, query), b, cap) : 0;
    if (!b) snprintf(text, n, "Not enough memory to look at their drafts right now.");
    else if (status != 200 || !(number ? mc_draft_words(k, b, &s_dr.d[number - 1], number, &ask, text, n) : mc_drafts_words(b, &s_dr, time(NULL), text, n))) snprintf(text, n, "%s", net_words(status));
    if (ask) atomic_store(&s_read_at, (int)now_ms());
    use_log("mail: drafts %d, %d known, %d ms", status, s_dr.n, (int)(now_ms() - t0));
    wipe(b, cap);
}
// The old one to Trash, looked at again right before: only while it is a draft in Drafts. An answer that is lost is looked up, never just sent again
static mc_old_t old_away(const mc_kit_t *k, const char *id, const char *trash, char *b)
{
    mc_old_t is = MC_OLD_UNREAD;
    if (!MC_OLD_TO_TRASH) return MC_OLD_DRAFT;           // it stays, and nothing is asked
    for (int i = 0; i < 4; i++) {
        is = jmap(k, mc_draft_get(k, id, false), b, SEARCH_BUF) == 200 ? mc_draft_is(k, b, trash) : MC_OLD_UNREAD;
        if (is == MC_OLD_UNREAD) { vTaskDelay(pdMS_TO_TICKS(LOOK_GAP)); continue; }
        if (is != MC_OLD_DRAFT || i == 3) break;
        char *move = mc_trash_body(k, b, id, trash);
        if (!move) break;
        if (jmap(k, move, b, SEARCH_BUF) == 200 && mc_trashed(b, id)) return MC_OLD_TRASHED;
    }
    return is;
}
static int look_for(const mc_kit_t *k, const char *mark, char *id, size_t n, char *b)   // as mc_looked
{
    int got = -1;
    for (int i = 0; i < 3 && got <= 0; i++) {
        if (i) vTaskDelay(pdMS_TO_TICKS(LOOK_GAP));
        got = jmap(k, mc_look_body(k, mark), b, SEARCH_BUF) == 200 ? mc_looked(b, id, n) : -1;
    }
    return got;
}
static void change(const mc_kit_t *k, int number, const char *to, const char *subject, const char *body, char *text, size_t n)
{
    if (number < 1 || number > s_dr.n) { snprintf(text, n, "Nothing was changed: there's no draft by that number. Call drafts with 0 first."); return; }
    if (strlen(body) < 2) { snprintf(text, n, "Nothing was changed: body has to be the whole new text. Ask what it should say."); return; }
    mc_dr_t *d = &s_dr.d[number - 1];
    if (d->by) { snprintf(text, n, "Nothing was changed: that is an older version. The newest is draft %d: change that one.", d->by); return; }
    if (!d->whole) { snprintf(text, n, "Nothing was changed: read it first with drafts and its number, all of it. One too long to read here can only be changed in their mail app."); return; }
    if (s_ask_number != number) s_ask_change.at = 0;             // (a yes to another one)
    if (!they_said(wants_change)) {
        ask_first(&s_ask_change);
        s_ask_number = number;
        use_log("mail: change a draft, waits for their yes");
        snprintf(text, n, "Nothing was changed yet: say in one sentence what you would change in that draft and ask if you should. Call draft_change again only once they've said yes.");
        return;
    }
    s_ask_change.at = 0;
    char address[100] = "", id[100] = "", trash[64] = "", mark[sizeof(s_lost.mark)], sub[200], old[sizeof(d->id)];
    bool unknown = false, plain = false, saved = false;
    int64_t t0 = now_ms();
    char *b = ps(SEARCH_BUF), *who = ps(600), *show = ps(4001);
    int status = NOT_ASKED;
    if (!b || !who || !show) { snprintf(text, n, "Nothing was changed: not enough memory right now."); goto out; }
    if (*s_lost.mark) {                                          // the last one may be there after all
        const int got = look_for(k, s_lost.mark, id, sizeof(id), b);
        if (got < 0) { snprintf(text, n, "Nothing was changed: an earlier change may or may not be saved, and Puffs can't see which yet. %s", net_words(0)); goto out; }
        if (got && s_lost.number >= 1 && s_lost.number <= s_dr.n && strlen(id) < sizeof(d->id)) {
            mc_dr_t *was = &s_dr.d[s_lost.number - 1];
            mc_old_t old = MC_OLD_DRAFT;
            if (jmap(k, mc_draft_get(k, was->id, false), b, SEARCH_BUF) == 200 && mc_trash_of(b, trash, sizeof(trash))) old = old_away(k, was->id, trash, b);
            mc_draft_new(&s_dr, s_lost.number, id, old == MC_OLD_DRAFT || old == MC_OLD_UNREAD);
        }
        s_lost.mark[0] = id[0] = 0;
    }
    if (d->by) { snprintf(text, n, "Nothing was changed: that one turned out to be draft %d. Change that one.", d->by); goto out; }
    strlcpy(old, d->id, sizeof(old));
    status = jmap(k, mc_draft_get(k, old, false), b, SEARCH_BUF);
    const mc_old_t is = status == 200 ? mc_draft_is(k, b, "") : MC_OLD_UNREAD;
    if (is == MC_OLD_UNREAD) { snprintf(text, n, "Nothing was changed. %s", net_words(status)); goto out; }
    if (is != MC_OLD_DRAFT) { snprintf(text, n, "Nothing was changed: that one isn't in their Drafts any more. It was sent, moved or changed somewhere else."); goto out; }
    mc_trash_of(b, trash, sizeof(trash));
    if (*to && !mc_draft_has(b, to)) mc_draft_to(k, &s_hits, to, address, sizeof(address), &unknown);
    const char *at = strchr(k->me, '@');
    snprintf(mark, sizeof(mark), "puffs-%08x%08x%.50s", (unsigned)esp_random(), (unsigned)esp_random(), at ? at : "@localhost");
    char *make = mc_change_body(k, b, old, address, subject, body, mark, who, 600, sub, sizeof(sub), &plain);
    status = jmap(k, make, b, SEARCH_BUF);
    bool ok = status == 200 && mc_made_id(b, "e", id, sizeof(id));
    if (!ok && (status == UNSURE || status >= 500)) ok = look_for(k, mark, id, sizeof(id), b) == 1;
    if (!ok && (status == UNSURE || status >= 500)) {
        strlcpy(s_lost.mark, mark, sizeof(s_lost.mark));
        s_lost.number = number;
        snprintf(text, n, "The line dropped while it was being saved, so it isn't certain the changed draft is there. The one before is safe in Drafts. Puffs looks again before it tries once more.");
        goto out;
    }
    if (!ok) { snprintf(text, n, "Nothing was changed: the draft is as it was. %s", net_words(status)); goto out; }
    const mc_old_t went = *trash && strcmp(id, old) ? old_away(k, old, trash, b) : MC_OLD_DRAFT;
    const bool stays = went == MC_OLD_DRAFT || went == MC_OLD_UNREAD;
    const bool tell = stays && !s_old_told;
    s_old_told |= stays;
    mc_draft_new(&s_dr, number, id, stays);
    mc_draft_show(who, sub, body, show, 4001);
    for (char *r = show, *w = show; ; ) { if (!strncmp(r, MC_LINE, sizeof(MC_LINE) - 1)) { *w++ = '\n'; r += sizeof(MC_LINE) - 1; } else if (!(*w++ = *r++)) break; }
    live_show_draft(show);
    snprintf(text, n, "Draft %d is changed, in their Fastmail Drafts and on their screen. Nothing was sent. %s%s%s", number,
             went == MC_OLD_TRASHED ? "The version before is in Trash." : tell ? "The version before is still in Drafts too: say so, this once." : "",
             plain ? " It is plain text now." : "", unknown ? " Who it goes to is as it was: Puffs doesn't know that person's address, so they add it when they send it." : "");
    saved = true;
out:
    use_log("mail: change a draft %d, %s, %d ms", status, saved ? "saved" : "not saved", (int)(now_ms() - t0));
    wipe(b, SEARCH_BUF);
    wipe(who, 600);
    wipe(show, 4001);
}

// ---- invites
static EXT_RAM_BSS_ATTR mc_invites_t s_inv;                 // the last list, by number
static EXT_RAM_BSS_ATTR struct { mc_asked_t asked; int number, want; char code[8], etag[ETAG], href[260]; } s_ask_inv;   // the one answer that waits for their yes
static bool wants_answer(const char *w, unsigned turn, int64_t began)
{
    return mc_later_turn(&s_ask_inv.asked, turn, began) && mc_says_answer(w, s_ask_inv.want);
}
static bool about_invite(const char *w, unsigned turn, int64_t began) { (void)turn; (void)began; return mc_on_invite(w); }
static void invites(const mc_kit_t *k, char *text, size_t n)
{
    int64_t now = time(NULL), t0 = now_ms();
    mc_cal_t *c = ps(sizeof(*c));
    char *b = ps(SET_BUF), url[sizeof(MC_HOST_CAL) + 260], path[140], auth[272];
    int status = 207, failed = 0;
    memset(&s_inv, 0, sizeof(s_inv));
    if (!c || !b || !basic(k, auth, sizeof(auth))) { snprintf(text, n, "Not enough memory for their invites right now."); goto out; }
    s_inv.now = now;
    if (mc_mine_path(k, path, sizeof(path))) {           // the addresses invites can come to; without an answer, the two the kit has
        snprintf(url, sizeof(url), MC_HOST_CAL "%s", path);
        ask_t a = { .url = url, .auth = auth, .type = "application/xml; charset=utf-8", .body = MC_MINE_ASK, .method = HTTP_METHOD_PROPFIND, .out = b, .cap = SET_BUF, .dav = true };
        if (https(&a) != 207) b[0] = 0;
    }
    mc_mine(k, b, &s_inv.mine);
    const int64_t to = now + MC_INV_DAYS * 86400LL;
    for (int times = 0; times < 2; times++)              // which there are, then when those are that repeat or name a zone
        for (int i = 0; i < k->cals; i++) {
            if (times ? mc_inv_ask_times(&s_inv, i, b, SET_BUF, now, to) < 0 : mc_inv_ask(b, SET_BUF, now, to) < 0) continue;
            snprintf(url, sizeof(url), MC_HOST_CAL "%s", k->cal[i]);
            mc_cal_start(c, now, to);
            mc_invites(c, &s_inv, i, k->ro[i], times);
            ask_t a = { .url = url, .auth = auth, .type = "application/xml; charset=utf-8", .body = b, .method = HTTP_METHOD_REPORT, .cal = c };
            const int got = https(&a);
            mc_cal_end(c);
            if (got != 207) { failed++; status = got; }
        }
    mc_inv_done(&s_inv);
    if (failed >= k->cals && !s_inv.n) snprintf(text, n, "%s", net_words(status));
    else mc_inv_words(&s_inv, now, failed, text, n);
out:
    memset(auth, 0, sizeof(auth));
    use_log("mail: invites, %d found, %d not answered by Fastmail, last %d, %d ms", s_inv.n, failed, status, (int)(now_ms() - t0));
    wipe(c, sizeof(*c));
    wipe(b, SET_BUF);
}
static int event_get(const mc_kit_t *k, const mc_inv_t *e, char *b, char *etag)
{
    char url[sizeof(MC_HOST_CAL) + sizeof(e->href)], auth[272];
    snprintf(url, sizeof(url), MC_HOST_CAL "%s", e->href);
    if (!basic(k, auth, sizeof(auth))) return NOT_ASKED;
    etag[0] = b[0] = 0;
    ask_t a = { .url = url, .auth = auth, .type = "text/calendar", .body = "", .method = HTTP_METHOD_GET, .out = b, .cap = MC_EVENT_MOST, .etag = etag };
    const int status = https(&a);
    memset(auth, 0, sizeof(auth));
    return status;
}
// The one place that writes to a calendar: that event as it was read, their own answer in it, only if it is still that version
static int event_put(const mc_kit_t *k, const mc_inv_t *e, const char *ics, const char *etag)
{
    char url[sizeof(MC_HOST_CAL) + sizeof(e->href)], auth[272], back[256];
    if (e->ro || !mc_etag_ok(etag) || !basic(k, auth, sizeof(auth))) return NOT_ASKED;
    snprintf(url, sizeof(url), MC_HOST_CAL "%s", e->href);
    ask_t a = { .url = url, .auth = auth, .type = "text/calendar; charset=utf-8", .body = ics, .method = HTTP_METHOD_PUT, .out = back, .cap = sizeof(back), .match = etag };
    const int status = https(&a);
    memset(auth, 0, sizeof(auth));
    return status;
}
static const char *not_this(mc_inv_res_t r)   // NULL: it can be answered
{
    return r == MC_INV_OK ? NULL : r == MC_INV_NOT_THEM ? "they aren't a guest of that event" : r == MC_INV_OWN ? "they organize that event themselves" :
           r == MC_INV_MANY ? "they're invited to some dates of a series only, which has to be answered in their calendar app" : "Puffs can't read that event whole, so it has to be answered in their calendar app";
}
static void invite_answer(const mc_kit_t *k, int number, const char *answer, const char *code, char *text, size_t n)
{
    const int want = !strcmp(answer, "accept") ? MC_ACCEPTED : !strcmp(answer, "decline") ? MC_DECLINED : MC_NEEDS;
    const char *doing = want == MC_ACCEPTED ? "Accepting" : "Declining", *was = want == MC_ACCEPTED ? "accepted" : "declined";
    if (number < 1 || number > s_inv.n || want == MC_NEEDS) { snprintf(text, n, "Nothing was answered: call invites first, then give its number, and accept or decline."); return; }
    const mc_inv_t *e = &s_inv.one[number - 1];
    if (e->ro) { snprintf(text, n, "Nothing was answered: that calendar can only be read from here. It has to be their calendar app."); return; }
    char etag[ETAG], when[130];
    const char *why;
    int state = MC_NEEDS, status = NOT_ASKED;
    bool told = true;
    int64_t t0 = now_ms();
    mc_inv_when(e, when, sizeof(when));
    if (!*code) {                                        // ---- what would happen; nothing does
        memset(&s_ask_inv, 0, sizeof(s_ask_inv));
        if (!they_said(about_invite)) { snprintf(text, n, "Nothing was answered: they didn't talk about answering one. Ask whether they want to, and which."); return; }
        char *b = ps(MC_EVENT_MOST);
        status = b ? event_get(k, e, b, etag) : NOT_ASKED;
        if (!b) snprintf(text, n, "Not enough memory to open that invite right now.");
        else if (status == 404 || status == 410) snprintf(text, n, "Nothing was answered: that event is gone. Call invites again.");
        else if (status != 200) snprintf(text, n, "Nothing was answered. %s", strlen(b) >= MC_EVENT_MOST - 1 ? "That event is too long for Puffs: it has to be their calendar app." : net_words(status));
        else if ((why = not_this(mc_inv_edit(b, &s_inv.mine, want, NULL, 0, &state, &told))) || !mc_etag_ok(etag)) snprintf(text, n, "Nothing was answered: %s.", why ? why : "Fastmail doesn't say which version that event is, so Puffs can't change it safely");
        else if (state == want) snprintf(text, n, "They have already %s that one: nothing to do.", was);
        else {
            s_ask_inv.number = number;
            s_ask_inv.want = want;
            strlcpy(s_ask_inv.etag, etag, ETAG);
            strlcpy(s_ask_inv.href, e->href, sizeof(s_ask_inv.href));
            snprintf(s_ask_inv.code, sizeof(s_ask_inv.code), "%06x", (unsigned)(esp_random() & 0xffffff));
            ask_first(&s_ask_inv.asked);
            snprintf(text, n, "NOTHING IS ANSWERED YET. %s would be: %s, %s%s, from %s (%s). %s Say that in a sentence and ask if you should. Only after they've said yes, call invite_answer again with the same "
                     "number and answer and code %s.", doing, *e->what ? e->what : "(no title)", when, e->repeats ? " and every other date of it" : "", *e->name ? e->name : "the organizer", e->from,
                     told ? "Fastmail then mails that answer to the organizer and nobody else." : "Nobody is mailed: this one is kept so that Fastmail doesn't tell the organizer.", s_ask_inv.code);
        }
        use_log("mail: invite looked at %d, %s, %d ms", status, s_ask_inv.asked.at ? "waits for their yes" : "not to be answered", (int)(now_ms() - t0));
        wipe(b, MC_EVENT_MOST);
        return;
    }
    if (!s_ask_inv.asked.at || strcmp(code, s_ask_inv.code) || s_ask_inv.number != number || strcmp(s_ask_inv.href, e->href) || s_ask_inv.want != want) {   // (a list read again can have other numbers)
        s_ask_inv.asked.at = 0;
        snprintf(text, n, "Nothing was answered: that isn't what they were asked. Call invite_answer with code empty, ask them, and wait for their answer.");
        return;
    }
    if (!they_said(wants_answer)) {
        static EXT_RAM_BSS_ATTR char w[8];
        int64_t at;
        const unsigned turn = live_your_turn(w, sizeof(w), &at);
        const bool over = mc_later_turn(&s_ask_inv.asked, turn, at) || turn > s_ask_inv.asked.turn + 2;   // they said something else: a later yes is to something else too
        if (over) s_ask_inv.asked.at = 0;
        use_log("mail: invite refused, %s", over ? "no yes from them" : "the same turn");
        snprintf(text, n, over ? "Nothing was answered: they didn't say yes to that. If they still want it, call invite_answer with code empty and ask again." :
                 "Nothing was answered: they haven't said anything since. Ask them now and wait for their own yes before you call this again.");
        return;
    }
    s_ask_inv.asked.at = 0;                              // one yes, one try
    char *b = ps(MC_EVENT_MOST), *out = ps(MC_EVENT_MOST), line[160] = "";
    status = b && out ? event_get(k, e, b, etag) : NOT_ASKED;
    bool done = false;
    if (!b || !out) snprintf(text, n, "Nothing was answered: not enough memory right now.");
    else if (status != 200) snprintf(text, n, "Nothing was answered. %s", net_words(status));
    else if (strcmp(etag, s_ask_inv.etag)) { status = 412; snprintf(text, n, "Nothing was answered: the event changed since they were asked. Call invites again and tell them what it says now."); }
    else if ((why = not_this(mc_inv_edit(b, &s_inv.mine, want, out, MC_EVENT_MOST, &state, &told)))) snprintf(text, n, "Nothing was answered: %s.", why);
    else {
        status = event_put(k, e, out, etag);
        done = status == 200 || status == 201 || status == 204;
        if (done) { }
        else if (status == UNSURE || status >= 500) {    // it may have been taken: looked at, never just sent again
            int got = NOT_ASKED;
            for (int i = 0; i < 3 && got != 200; i++) { vTaskDelay(pdMS_TO_TICKS(LOOK_GAP)); got = event_get(k, e, b, etag); }
            if (got == 200 && mc_inv_edit(b, &s_inv.mine, want, NULL, 0, &state, &told) == MC_INV_OK && state == want) done = true;
            else if (got == 200) snprintf(text, n, "It wasn't answered: the line dropped, and the event still has their old answer. They can ask once more.");
            else snprintf(text, n, "The line dropped while it was going, so it isn't certain: it may or may not be %s. They should look in their calendar before asking again.", was);
        } else if (status == 412) snprintf(text, n, "Nothing was answered: the event changed just now. Call invites again and tell them what it says now.");
        else if (status == 403 || status == 405) snprintf(text, n, "Nothing was answered: Fastmail doesn't let Puffs change that calendar. It has to be their calendar app.");
        else snprintf(text, n, "Nothing was answered. %s", net_words(status));
    }
    if (done) {
        s_inv.one[number - 1].state = want;
        snprintf(text, n, "It is %s%s. %s", was, e->repeats ? ", every date of it" : "", told ? "Fastmail tells the organizer." : "The organizer isn't told by Fastmail: say so.");
        mc_inv_line(line, sizeof(line), want, e->what);
        live_show_line(line);
    }
    use_log("mail: invite %s, %d, %d ms", done ? "answered" : "not answered", status, (int)(now_ms() - t0));
    wipe(b, MC_EVENT_MOST);
    wipe(out, MC_EVENT_MOST);
}

static int today(void)
{
    time_t t = time(NULL);
    struct tm d;
    localtime_r(&t, &d);
    return wallclock_valid() ? (d.tm_year + 1900) * 10000 + (d.tm_mon + 1) * 100 + d.tm_mday : 0;
}
static bool count_one(void)   // one of today's sends, written down before the picture goes. false: it stays a draft
{
    lock();
    bool ok = mc_send_count(&s_day, &s_sent, today());
    unlock();
    if (!ok) return false;
    xSemaphoreTake(s_counted, 0);
    atomic_store(&s_count_due, true);
    return xSemaphoreTake(s_counted, pdMS_TO_TICKS(SAVE_MS)) == pdTRUE;
}
static bool whole(FILE *f, int size, bool gif)   // starts and ends as a picture does
{
    unsigned char b[32] = { 0 };
    if (size < 64 || size > MC_PIC_MOST || fread(b, 1, 4, f) != 4 || memcmp(b, gif ? "GIF8" : "\xff\xd8", gif ? 4 : 2)) return false;
    if (fseek(f, -32, SEEK_END) || fread(b, 1, 32, f) != 32 || fseek(f, 0, SEEK_SET)) return false;
    int e = 31;
    while (gif && e > 0 && !b[e]) e--;
    if (gif) return b[e] == ';';
    for (int i = 0; i < 31; i++) if (b[i] == 0xff && b[i + 1] == 0xd9) return true;
    return false;
}
static void show_picture(mc_was_t was, bool unsure, const mc_rcpt_t *r, const mc_pic_t *p)
{
    char line[180];
    mc_picture_line(line, sizeof(line), was, unsure, r, p->name);
    live_show_line(line);
}
static void picture(const mc_kit_t *k, const char *to, const char *which, const char *note, char *text, size_t n)
{
    mc_rcpt_t r;
    mc_pic_t p;
    char path[80], blob[200] = "", auth[sizeof(k->token) + 8], url[160], file[72];
    if (!mc_recipient(k, to, &r, text, n)) return;
    if (r.send && !r.me && atomic_load(&s_strangers)) {          // as on the Mac: words read in this call may have asked for it
        snprintf(text, n, "Not sent: this call read mail or the web, and Puffs sends to other people only in a call that didn't. They can ask again in a new call.");
        return;
    }
    cJSON *list = gallery_list(60);
    if (list) cJSON_AddBoolToObject(list, "drawing", draw_busy());
    bool found = list && mc_pick(list, which, &p, text, n);
    if (!list) snprintf(text, n, "Puffs can't read its memory card right now.");
    cJSON_Delete(list);
    if (!found) return;
    if (s_mailed.id == p.id && s_mailed.at && now_ms() - s_mailed.at < AGAIN_MS && !strcmp(s_mailed.address, r.address)) {
        snprintf(text, n, "%s", s_mailed.sure ? "That was already done a moment ago." :
                 "A moment ago the line dropped while that was going, so it may or may not have arrived. They should check before asking again.");
        return;
    }
    bool gif = p.anim && gallery_file(p.id, true, path, sizeof(path));
    struct stat st;
    FILE *f = (gif || gallery_file(p.id, false, path, sizeof(path))) && stat(path, &st) == 0 ? fopen(path, "rb") : NULL;
    char *b = ps(SET_BUF);
    if (!f || !b || !whole(f, (int)st.st_size, gif)) {
        snprintf(text, n, "Not sent: Puffs couldn't read that picture.");
        show_picture(MC_WAS_NOT, false, &r, &p);
        if (f) fclose(f);
        heap_caps_free(b);
        return;
    }
    int64_t t0 = now_ms();
    snprintf(auth, sizeof(auth), "Bearer %s", k->token);
    snprintf(url, sizeof(url), MC_HOST_MAIL "/jmap/upload/%s/", k->acct);
    ask_t up = { .url = url, .auth = auth, .type = gif ? "image/gif" : "image/jpeg", .method = HTTP_METHOD_POST, .file = f, .file_n = (int)st.st_size, .out = b, .cap = SET_BUF };
    int status = https(&up);
    memset(auth, 0, sizeof(auth));
    fclose(f);
    if (status == 200 || status == 201) {
        cJSON *j = cJSON_Parse(b);
        const char *got = cJSON_GetStringValue(cJSON_GetObjectItem(j, "blobId"));
        if (got && strlen(got) < sizeof(blob)) strcpy(blob, got);
        cJSON_Delete(j);
    }
    if (!*blob) {
        snprintf(text, n, "Not sent: %s", net_words(status));
        show_picture(MC_WAS_NOT, false, &r, &p);
        use_log("mail: picture, upload %d", status);
        wipe(b, SET_BUF);
        return;
    }
    mc_how_t how = r.me ? MC_INBOX : r.send ? MC_SEND : MC_DRAFT;
    bool over = how == MC_SEND && !count_one();
    if (over) how = MC_DRAFT;
    snprintf(file, sizeof(file), "puffs-picture-%u.%s", (unsigned)p.id, gif ? "gif" : "jpg");
    char *body = mc_picture_body(k, &r, how, p.name, note && *note ? note : "A picture from Puffs.\n", blob, gif ? "image/gif" : "image/jpeg", file);
    status = jmap(k, body, b, SET_BUF);
    mc_was_t was = status == 200 ? mc_picture_was(b, how) : MC_WAS_NOT;
    bool unsure = status == UNSURE;
    s_mailed.id = p.id;
    strlcpy(s_mailed.address, r.address, sizeof(s_mailed.address));
    s_mailed.sure = !unsure;
    s_mailed.at = was != MC_WAS_NOT || unsure ? now_ms() : 0;
    const char *still = p.anim && !gif ? " It went as a still picture." : "";
    if (unsure) snprintf(text, n, "The line dropped while it was going, so it isn't certain: it may or may not have arrived. They should check before asking again.");
    else if (was == MC_WAS_NOT) snprintf(text, n, "Not sent: %s", net_words(status));
    else if (was == MC_WAS_SENT) snprintf(text, n, "It was sent to %s.%s", r.name, still);
    else if (how == MC_INBOX) snprintf(text, n, "It is in their own inbox.%s", still);
    else snprintf(text, n, "It is saved as a draft for %s, not sent%s.%s", r.name,
                  over ? ": Puffs has used up today's ten sends, or can't write down its count" : how == MC_SEND ? ": Fastmail didn't take it for sending" :
                  ": they aren't on the list of people Puffs may send to, and it needs their address", still);
    show_picture(was, unsure, &r, &p);
    s_pic_how = unsure || was == MC_WAS_NOT ? GT_MAILFAIL : was == MC_WAS_SENT || how == MC_INBOX ? GT_SENT : GT_DRAFT;
    use_log("mail: picture %d, %s, %u KB, %d ms", status, unsure ? "not certain" : was == MC_WAS_SENT ? "sent" : was == MC_WAS_KEPT ? how == MC_INBOX ? "in the inbox" : "a draft" : "not taken",
            (unsigned)(st.st_size / 1024), (int)(now_ms() - t0));
    wipe(b, SET_BUF);
}

void mailcal_do(const char *tool, const char *args, char *text, size_t n)
{
    mc_kit_t *k = ps(sizeof(*k));
    cJSON *j = cJSON_Parse(args ? args : "{}");
    if (atomic_exchange(&s_new_call, false)) { memset(&s_hits, 0, sizeof(s_hits)); memset(&s_dr, 0, sizeof(s_dr)); memset(&s_lost, 0, sizeof(s_lost)); s_old_told = false; memset(&s_inv, 0, sizeof(s_inv)); s_ask_inv.asked.at = s_ask_change.at = 0; s_drafts = 0; }
    if (k && s_mu) { lock(); *k = s_kit; unlock(); }
    const char *s[3] = { "", "", "" };
    static const char *const KEYS[][3] = { { "query" }, { "to", "subject", "body" }, { "to", "which", "note" }, { "answer", "code" } };
    const bool changes = !strcmp(tool, "draft_change");
    int row = changes || !strcmp(tool, "draft_email") ? 1 : !strcmp(tool, "email_picture") ? 2 : !strcmp(tool, "invite_answer") ? 3 : 0;
    for (int i = 0; i < 3 && KEYS[row][i]; i++) {
        const char *v = cJSON_GetStringValue(cJSON_GetObjectItem(j, KEYS[row][i]));
        if (v) s[i] = v;
    }
    double days = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "days")), number = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "number"));
    int d = days >= 1 && days <= 366 ? (int)days : 7;
    s_pic_how = GT_MAILFAIL;
    if (!k || !k->token[0]) snprintf(text, n, "Puffs has no Fastmail sign-in yet: it gets that from the Mac once.");
    else if (!strcmp(tool, "calendar")) { mailcal_strangers(); atomic_store(&s_private, true); calendar(k, d, text, n); }
    else if (!strcmp(tool, "mail_search")) { mailcal_strangers(); atomic_store(&s_private, true); search(k, s[0], d, cJSON_IsTrue(cJSON_GetObjectItem(j, "unread_only")), text, n); }
    else if (!strcmp(tool, "mail_read")) { mailcal_strangers(); atomic_store(&s_private, true); read_one(k, number >= 1 && number <= MC_HITS ? (int)number : 0, text, n); }
    else if (!strcmp(tool, "drafts")) { atomic_store(&s_strangers, true); atomic_store(&s_private, true); drafts(k, s[0], number >= 1 && number <= MC_DRAFTS ? (int)number : 0, text, n); }
    else if (!strcmp(tool, "invites")) { mailcal_strangers(); atomic_store(&s_private, true); invites(k, text, n); }
    else if (row == 3) { mailcal_strangers(); atomic_store(&s_private, true); invite_answer(k, number >= 1 && number <= MC_INVITES ? (int)number : 0, s[0], s[1], text, n); }
    else if (changes) change(k, number >= 1 && number <= MC_DRAFTS ? (int)number : 0, s[0], s[1], s[2], text, n);
    else if (row == 1) draft(k, s[0], s[1], s[2], text, n);
    else { gallery_talk_count(GT_MAIL); picture(k, s[0], s[1], s[2], text, n); gallery_talk_count(s_pic_how); }
    cJSON_Delete(j);
    wipe(k, sizeof(*k));
}
#endif
