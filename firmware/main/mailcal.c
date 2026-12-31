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
#include "nav.h"
#include "nvs.h"
#include "sync.h"
#include "talk.h"
#include "use_log.h"
#include "wallclock.h"

#define NS         "mailkit"             // NVS: "kit" (the JSON as the Mac sent it), "day" and "sent" (today's pictures)
#define HOURLY_MS  (60 * 60 * 1000LL)
#define RETRY_MS   60000
#define NET_MS     8000
#define SAVE_MS    3000
#define SEARCH_BUF (24 * 1024)
#define READ_BUF   (128 * 1024)          // a body of MC_BODY_ASK bytes as JSON
#define SET_BUF    (8 * 1024)
#define AGAIN_MS   120000                // the same picture to the same person this soon: a repeat of one ask

static SemaphoreHandle_t s_mu, s_counted;
static EXT_RAM_BSS_ATTR mc_kit_t s_kit;                  // s_mu
static EXT_RAM_BSS_ATTR char s_raw[MC_KIT_MAX + 1];      // s_mu: for flash
static atomic_bool s_have, s_save, s_erase, s_count_due, s_task_on;
static int s_day, s_sent;                                // s_mu
static int64_t s_ask_at;                                 // the main task's
static EXT_RAM_BSS_ATTR mc_hits_t s_hits;                // the tools task's, as all below
static int s_drafts;                                     // saved in this call
static atomic_bool s_new_call, s_strangers, s_private;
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
            s_kit = *got;
            strlcpy(s_raw, b, sizeof(s_raw));
            atomic_store(&s_have, true);
            atomic_store(&s_save, true);
        } else if (a == KIT_ERASE) {
            memset(&s_kit, 0, sizeof(s_kit));
            memset(s_raw, 0, sizeof(s_raw));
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
static void kit_task(void *arg)
{
    (void)arg;
    kit_ask();
    atomic_store(&s_task_on, false);
    chore_end();
    vTaskDeleteWithCaps(NULL);
}

static void flash_tick(void)
{
    static int64_t again_at;
    if (!(atomic_load(&s_save) || atomic_load(&s_erase) || atomic_load(&s_count_due)) || now_ms() < again_at) return;
    if (!atomic_load(&s_erase) && !atomic_load(&s_count_due) && !nav_still()) return;   // the sign-in alone, which nobody waits for: a write to flash stops both cores, never while something moves (31 Dec)
    if (xSemaphoreTake(s_mu, 0) != pdTRUE) return;       // next time round: the main loop never waits
    nvs_handle_t h;
    esp_err_t e = nvs_open(NS, NVS_READWRITE, &h);
    if (e == ESP_OK) {
        bool count = atomic_load(&s_count_due), save = atomic_load(&s_save);
        if (atomic_load(&s_erase)) nvs_erase_key(h, "kit");
        if (count) { e = nvs_set_i32(h, "day", s_day); if (e == ESP_OK) e = nvs_set_i32(h, "sent", s_sent); }
        if (e == ESP_OK) e = nvs_commit(h);
        if (count) { atomic_store(&s_count_due, false); if (e == ESP_OK) xSemaphoreGive(s_counted); }   // not written: the picture stays a draft
        if (e == ESP_OK) atomic_store(&s_erase, false);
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
    if (now_ms() < s_ask_at || atomic_load(&s_task_on) || !sync_connected() || sync_away() || !mac_online() || live_busy() || talk_busy() || !chore_begin()) return;
    s_ask_at = now_ms() + (atomic_load(&s_have) ? HOURLY_MS : 5 * RETRY_MS);
    atomic_store(&s_task_on, true);
    if (xTaskCreateWithCaps(kit_task, "mailkit", 8192, NULL, 2, NULL, MALLOC_CAP_SPIRAM) != pdPASS) { atomic_store(&s_task_on, false); chore_end(); }
}

void mailcal_call_begin(void)
{
    atomic_store(&s_strangers, false);
    atomic_store(&s_private, false);
    atomic_store(&s_new_call, true);     // the numbers are the tools task's: it lets them go itself
}
void mailcal_strangers(void) { atomic_store(&s_strangers, true); }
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
} ask_t;
#define NOT_ASKED 0                                      // nothing got there
#define UNSURE    (-1)                                   // all of it was sent and no whole answer came

static int https(const ask_t *a)
{
    esp_http_client_config_t cfg = { .url = a->url, .method = a->method, .timeout_ms = NET_MS, .buffer_size = 2048, .buffer_size_tx = 2048,
                                     .crt_bundle_attach = esp_crt_bundle_attach, .disable_auto_redirect = true, .user_agent = "puffs" };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return NOT_ASKED;
    int n = a->file ? a->file_n : (int)strlen(a->body), sent = 0, k, in = 0, status = NOT_ASKED;
    esp_http_client_set_header(c, "Authorization", a->auth);
    esp_http_client_set_header(c, "Content-Type", a->type);
    esp_http_client_set_header(c, "Accept", a->cal ? "application/xml" : "application/json");
    if (a->cal) esp_http_client_set_header(c, "Depth", "1");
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
                    while (in < a->cap - 1 && (k = esp_http_client_read(c, a->out + in, a->cap - 1 - in)) > 0) in += k;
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
// Every calendar into c. how many didn't answer; -1: no memory
static int cal_read(const mc_kit_t *k, mc_cal_t *c, int days, int64_t now, mcl_raw_t *longs, int most, int *status)
{
    int64_t from, to;
    char *body = ps(1400), plain[sizeof(k->user) + sizeof(k->pass) + 2], b64[260], auth[272];
    int failed = 0;
    size_t bn = 0;
    snprintf(plain, sizeof(plain), "%s:%s", k->user, k->pass);
    bool ok = body && mbedtls_base64_encode((unsigned char *)b64, sizeof(b64), &bn, (const unsigned char *)plain, strlen(plain)) == 0;
    memset(plain, 0, sizeof(plain));
    if (ok) {
        mc_cal_range(now, days, &from, &to);
        mc_cal_start(c, from, to);
        if (longs) mc_cal_longs(c, longs, most, now);
        ok = (longs ? mc_cal_ask_more : mc_cal_ask)(body, 1400, from, to) > 0;
        snprintf(auth, sizeof(auth), "Basic %s", b64);
    }
    for (int i = 0; ok && i < k->cals; i++) {
        char url[sizeof(MC_HOST_CAL) + sizeof(k->cal[0])];
        snprintf(url, sizeof(url), MC_HOST_CAL "%s", k->cal[i]);
        ask_t a = { .url = url, .auth = auth, .type = "application/xml; charset=utf-8", .body = body, .method = HTTP_METHOD_REPORT, .cal = c, .idle = longs != NULL };
        int got = longs && (live_busy() || talk_busy()) ? NOT_ASKED : https(&a);
        mc_cal_end(c);
        if (got != 207) { failed++; *status = got; if (longs) break; if (got == 401) { failed = k->cals; break; } }
    }
    memset(b64, 0, sizeof(b64));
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
        const int failed = k->cals && k->user[0] ? cal_read(k, c, days, now, raw, most, &status) : -1;
        if (!failed) n = mc_cal_longs_n(c);
        else use_log("calendar: %d of %d didn't answer, last %d", failed, k->cals, status);
    }
    wipe(k, sizeof(*k));
    wipe(c, sizeof(*c));
    return n;
}
static void calendar(const mc_kit_t *k, int days, char *text, size_t n)
{
    int64_t now = time(NULL), t0 = now_ms();
    mc_cal_t *c = ps(sizeof(*c));
    int status = 0, failed = c ? cal_read(k, c, days, now, NULL, 0, &status) : -1;
    if (failed < 0) snprintf(text, n, "Not enough memory for the calendar right now.");
    else if (failed == k->cals) snprintf(text, n, "%s", net_words(status));
    else mc_cal_words(c, now, days, failed, text, n);
    use_log("mail: calendar, %d of %d answered, %d events, %d not placed, last %d, %d ms", k->cals - failed, k->cals, c ? c->n : 0, c ? c->unplaced : 0,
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
    if (strlen(body) < 2) { snprintf(text, n, "Not saved: the draft has no text yet. Ask what it should say."); return; }
    mc_draft_to(k, &s_hits, to, address, sizeof(address), &unknown);
    char *b = ps(SET_BUF), *show = ps(4001);
    int status = b ? jmap(k, mc_draft_body(k, address, subject, body), b, SET_BUF) : 0;
    bool ok = status == 200 && mc_made_id(b, "e", id, sizeof(id));
    if (ok) {
        if (show) { mc_draft_show(address, subject, body, show, 4001); live_show_draft(show); }
        snprintf(text, n, "The draft is in their Fastmail Drafts and on their screen. Nothing was sent.%s%s",
                 !*address ? unknown ? " Puffs doesn't know that person's address: say they add it when they send it." : " It has no address yet." : "",
                 s_drafts++ ? " The earlier draft of this call is still there too: Puffs never deletes mail." : "");
    } else snprintf(text, n, "%s %s", status == UNSURE ? "It isn't certain the draft was saved." : "The draft wasn't saved.", net_words(status));
    use_log("mail: draft %d, %s", status, ok ? "saved" : "not saved");
    wipe(b, SET_BUF);
    wipe(show, 4001);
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
    if (atomic_exchange(&s_new_call, false)) { memset(&s_hits, 0, sizeof(s_hits)); s_drafts = 0; }
    if (k && s_mu) { lock(); *k = s_kit; unlock(); }
    const char *s[3] = { "", "", "" };
    static const char *const KEYS[][3] = { { "query" }, { "to", "subject", "body" }, { "to", "which", "note" } };
    int row = !strcmp(tool, "draft_email") ? 1 : !strcmp(tool, "email_picture") ? 2 : 0;
    for (int i = 0; i < 3 && KEYS[row][i]; i++) {
        const char *v = cJSON_GetStringValue(cJSON_GetObjectItem(j, KEYS[row][i]));
        if (v) s[i] = v;
    }
    double days = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "days")), number = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "number"));
    int d = days >= 1 && days <= 366 ? (int)days : 7;
    s_pic_how = GT_MAILFAIL;
    if (!k || !k->token[0]) snprintf(text, n, "Puffs has no Fastmail sign-in yet: it gets that from the Mac once.");
    else if (!strcmp(tool, "calendar")) { atomic_store(&s_strangers, true); atomic_store(&s_private, true); calendar(k, d, text, n); }
    else if (!strcmp(tool, "mail_search")) { atomic_store(&s_strangers, true); atomic_store(&s_private, true); search(k, s[0], d, cJSON_IsTrue(cJSON_GetObjectItem(j, "unread_only")), text, n); }
    else if (!strcmp(tool, "mail_read")) { atomic_store(&s_strangers, true); atomic_store(&s_private, true); read_one(k, number >= 1 && number <= MC_HITS ? (int)number : 0, text, n); }
    else if (row == 1) draft(k, s[0], s[1], s[2], text, n);
    else { gallery_talk_count(GT_MAIL); picture(k, s[0], s[1], s[2], text, n); gallery_talk_count(s_pic_how); }
    cJSON_Delete(j);
    wipe(k, sizeof(*k));
}
#endif
