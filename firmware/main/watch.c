// watch.c: Watching: the "waiting on you" queue from the Mac (mail and to-do), and the watches you start by voice.
// (the header, watch.h, describes how it is used)
#include "watch.h"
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
#include "audio.h"
#include <math.h>
#include "avatar.h"
#include "nav.h"
#include "gesture_physics.h"
#include "sync.h"
#include "talk.h"
#include "sprites.h"
#include "wav.h"
#include "sdkconfig.h"

static const char *TAG = "watch";

LV_FONT_DECLARE(inter_semibold_16);
LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_regular_22);
LV_FONT_DECLARE(inter_regular_26);
LV_FONT_DECLARE(inter_bold_28);

#define COL_ORANGE 0xFF9F0A
#define COL_PURPLE 0xAF52DE
#define COL_BLUE   0x0A84FF
#define COL_YELLOW 0xFFD60A
#define COL_GREY   0x8E8E93
#define COL_ROW    0x1C1C1E
#define COL_BTN    0x3A3A3C
// one button style everywhere (owner, 9 Dec): every no is red, every yes green
#define COL_NO     0xFF453A
#define COL_YES    0x30D158

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// ------------------------------------------------------------------ data
#define MAX_ITEMS  12
#define MAX_DRAFTS 8
typedef struct { char id[24], title[48], source[12], question[640], to[40], kind[8]; int age; } witem_t;   // question: the whole line (168 cut it mid-sentence, owner 11 Dec 6:02)
#define MAX_WATCHES 10
typedef struct { char id[16], title[48], line[96], status[168]; } wwatch_t;   // your own watches (owner, 9 Dec)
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
    bool fresh;   // new data for the UI
} s_d;   // in PSRAM (extram.lf): its defaults are set in watch_init
static SemaphoreHandle_t s_mu;

// the draft being shown
static struct {
    char id[24], to[40], subject[128], where[16], heard[160];
    char *body;            // PSRAM
    int changed[200], nchanged;
    bool fresh, failed;
} s_dr;

static volatile bool s_speaking, s_listening, s_working;
// the draft conversation (Chat style): what you said and what Puffs answered
static char s_cv_heard[400], s_cv_say[800];   // no caps: the whole answer shows
typedef struct { lv_obj_t *lbl; int shown; int64_t next; int h; } reveal_t;
static reveal_t s_rv_you, s_rv_pal;
static int64_t s_pal_at;   // when Puffs' answer arrived
static bool s_pal_wait;    // answer in, voice not started yet
static volatile bool s_cv_new;   // the worker filled them in
static volatile bool s_cv_on;
static volatile bool s_boot_stop;   // BOOT pressed while listening
static char s_cv_part[200];       // live words so far (the Mac's rough pass), while you talk
static volatile bool s_cv_part_new;    // the draft conversation is open (the worker can't see the view)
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
static int request(const char *path, esp_http_client_method_t m, const void *head, int hlen,
                   const void *body2, int blen, char *out, int cap, int timeout)
{
    sync_seal_t *seal = NULL;
    if (hlen < 0) hlen = 0;
    if (blen < 0) blen = 0;
    esp_http_client_handle_t c = client(path, m, timeout, hlen + blen > 0, &seal);
    if (!c) return -1;
    int got = -1;
    // away from home the body goes out sealed (a little longer), and the answer is opened
    if (esp_http_client_open(c, sync_http_len(seal, hlen) + sync_http_len(seal, blen)) == ESP_OK) {
        bool ok = sync_http_write(c, seal, head, hlen, blen == 0) && sync_http_write(c, seal, body2, blen, true);
        if (ok && esp_http_client_fetch_headers(c) >= 0 && esp_http_client_get_status_code(c) == 200) {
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

static void copy_str(char *dst, size_t n, const cJSON *j)
{
    snprintf(dst, n, "%s", cJSON_IsString(j) ? j->valuestring : "");
}

static void parse_summary(const char *buf)
{
    cJSON *j = cJSON_Parse(buf);
    if (!j) return;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    const cJSON *cnt = cJSON_GetObjectItem(j, "count"), *items = cJSON_GetObjectItem(j, "items"), *it;
    s_d.count = cJSON_IsNumber(cnt) ? cnt->valueint : 0;
    s_d.n = 0;
    cJSON_ArrayForEach(it, items) {
        if (s_d.n >= MAX_ITEMS) break;
        witem_t *w = &s_d.items[s_d.n++];
        copy_str(w->id, sizeof(w->id), cJSON_GetObjectItem(it, "id"));
        copy_str(w->title, sizeof(w->title), cJSON_GetObjectItem(it, "title"));
        copy_str(w->source, sizeof(w->source), cJSON_GetObjectItem(it, "source"));
        copy_str(w->question, sizeof(w->question), cJSON_GetObjectItem(it, "question"));
        copy_str(w->to, sizeof(w->to), cJSON_GetObjectItem(it, "to"));
        copy_str(w->kind, sizeof(w->kind), cJSON_GetObjectItem(it, "kind"));
        const cJSON *a = cJSON_GetObjectItem(it, "age_min");
        w->age = cJSON_IsNumber(a) ? a->valueint : 0;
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
    s_d.fresh = true;
    xSemaphoreGive(s_mu);
    cJSON_Delete(j);
}

static void parse_draft(const char *buf)
{
    cJSON *j = cJSON_Parse(buf);
    s_dr.failed = !j || cJSON_GetObjectItem(j, "error");
    if (j && !s_dr.failed) {
        const cJSON *b = cJSON_GetObjectItem(j, "body");
        if (cJSON_IsString(b) && *b->valuestring) {
            copy_str(s_dr.to, sizeof(s_dr.to), cJSON_GetObjectItem(j, "to"));
            copy_str(s_dr.subject, sizeof(s_dr.subject), cJSON_GetObjectItem(j, "subject"));
            copy_str(s_dr.where, sizeof(s_dr.where), cJSON_GetObjectItem(j, "where"));
            size_t n = strlen(b->valuestring) + 1;
            char *nb = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
            if (nb) {
                memcpy(nb, b->valuestring, n);
                for (char *p = nb; *p; p++) if (*p == '#') *p = ' ';   // '#' is the recolour marker
                char *old = s_dr.body;
                s_dr.body = nb;
                heap_caps_free(old);
            }
            s_dr.nchanged = 0;
            const cJSON *c;
            cJSON_ArrayForEach(c, cJSON_GetObjectItem(j, "changed"))
                if (s_dr.nchanged < 200 && cJSON_IsNumber(c)) s_dr.changed[s_dr.nchanged++] = c->valueint;
        }
        copy_str(s_dr.heard, sizeof(s_dr.heard), cJSON_GetObjectItem(j, "heard"));
    }
    if (s_dr.failed) ESP_LOGW(TAG, "draft: the Mac didn't make it (%.80s)", buf ? buf : "no answer");
    s_dr.fresh = true;
    cJSON_Delete(j);
}

// ------------------------------------------------------------------ worker
typedef enum { J_SAY, J_DRAFT, J_ACT, J_SETTINGS, J_ASK, J_VOICE } jkind_t;
typedef struct { jkind_t k; char id[24]; char arg[48]; } job_t;
static QueueHandle_t s_q;

static void post_job(jkind_t k, const char *id, const char *arg)
{
    job_t j = { .k = k };
    snprintf(j.id, sizeof(j.id), "%s", id ? id : "");
    snprintf(j.arg, sizeof(j.arg), "%s", arg ? arg : "");
    if (s_q) xQueueSend(s_q, &j, 0);
}

static volatile bool s_hush;   // No / close: stop talking and listening at once
static volatile int64_t s_say_t0;   // when the last spoken clip started (ms)
static volatile int s_say_ms;       // and how long it runs: Puffs' words follow it

static void say(const char *id, const char *what)
{
    if (s_hush) return;
    char path[96];
    snprintf(path, sizeof(path), "/watch/say?id=%s&what=%s", id, what);
    const int cap = 16000 * 2 * 12;
    char *clip = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!clip) return;
    int got = request(path, HTTP_METHOD_GET, NULL, 0, NULL, 0, clip, cap, 15000);
    if (got >= 2 && !talk_busy() && !s_hush) {
        s_speaking = true;
        s_say_ms = (int)(got / 2 / 16);
        s_say_t0 = now_ms();
        audio_speaker_on(true);
        // a fifth of a second at a time, so No stops it at once
        const int16_t *pcm = (const int16_t *)clip;
        size_t n = got / 2, step = 3200;
        for (size_t o = 0; o < n && !s_hush; o += step) audio_play(pcm + o, n - o < step ? n - o : step);
        audio_speaker_on(false);
        s_speaking = false;
    }
    heap_caps_free(clip);
}

static volatile bool s_cv_chimed;
static volatile bool s_confirm_tap;   // Watch it was tapped: the falling notes come after "Sounds good" (owner, 9 Dec)
static volatile bool s_quiet_next;   // the next listen is a follow-up turn: no rising notes (a watch's plan)
// a watch proposed from + New watch (the worker fills it, the UI shows it)
static char s_prop_id[16], s_prop_plan[168], s_prop_heard[400];   // the conversation's "I'm listening" played: later turns open the mic quietly (owner, 9 Dec)
#define LISTEN_END_MS 2500   // quiet this long ends what you're saying (was 1000: it cut people off)
// Listen until a pause (or 30 s, or nothing in 6 s); returns the samples, or NULL
static const int16_t *mic_listen(size_t *n)
{
    if (s_hush) { *n = 0; return NULL; }
    // never open the mic over our own voice: wait out any reply or read-out, then a beat
    for (int i = 0; i < 200 && (s_speaking || talk_busy()); i++) vTaskDelay(pdMS_TO_TICKS(50));
    // the rising notes only when a conversation starts; follow-up turns open the
    // mic quietly once Puffs is done talking (owner, 9 Dec: no chime each turn)
    bool chime = !(s_cv_on && s_cv_chimed) && !s_quiet_next;
    s_quiet_next = false;
    if (s_cv_on) s_cv_chimed = true;
    vTaskDelay(pdMS_TO_TICKS(chime ? 250 : 200));   // the speaker's last sound dies away
    if (chime) {
        audio_chime_loud(true);
        vTaskDelay(pdMS_TO_TICKS(audio_chime_settle_ms()));   // the chime isn't you talking
    }
    ESP_LOGI(TAG, "mic open (%s)", chime ? "after the chime" : "follow-up turn, no chime");
    s_boot_stop = false;
    s_listening = true;
    audio_ptt_begin();
    int64_t t0 = now_ms();
    bool heard = false;
    // live words (drafts): the new audio goes to the Mac about once a second
    // and its rough transcript grows your bubble while you talk
    bool live = s_cv_on;
    char sid[20], lpath[64], ltext[200];
    snprintf(sid, sizeof(sid), "w%lld", (long long)(t0 % 100000000));
    size_t sent = 0;
    int64_t next_part = t0 + 1000;
    s_cv_part[0] = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(50));
        int64_t t = now_ms() - t0;
        if (s_hush) break;
        if (s_boot_stop) { ESP_LOGI(TAG, "BOOT: stop listening (%s)", heard ? "send what was said" : "nothing said"); break; }
        if (live && heard && now_ms() >= next_part) {
            next_part = now_ms() + 900;
            size_t have = 0;
            const int16_t *pk = audio_ptt_peek(&have);
            if (pk && have > sent) {
                snprintf(lpath, sizeof(lpath), "/watch/partial?s=%s", sid);
                int got = request(lpath, HTTP_METHOD_POST, NULL, 0, pk + sent, (int)((have - sent) * 2), ltext, sizeof(ltext) - 1, 3000);
                sent = have;
                if (got > 0) {
                    ltext[got] = 0;
                    if (*ltext && strcmp(ltext, s_cv_part)) { strlcpy(s_cv_part, ltext, sizeof(s_cv_part)); s_cv_part_new = true;
                        ESP_LOGI(TAG, "live words at %lld ms: %d chars", now_ms(), (int)strlen(ltext)); }
                }
            }
        }
        if (audio_voice_run_ms() > 250) heard = true;
        if (heard && audio_quiet_ms() >= LISTEN_END_MS) break;   // a real pause, not a breath (owner 9 Dec)
        if (!heard && t > 6000) break;
        if (t > 30000) break;
    }
    const int16_t *pcm = audio_ptt_end(n);
    s_listening = false;
    if (live && sent) {   // the Mac can stop its rough passes
        snprintf(lpath, sizeof(lpath), "/watch/partial?s=%s&end=1", sid);
        request(lpath, HTTP_METHOD_POST, NULL, 0, NULL, 0, ltext, sizeof(ltext) - 1, 2000);
    }
    if (!(s_hush && s_confirm_tap)) audio_chime(false);   // "stopped listening"
    ESP_LOGI(TAG, "listened %u samples (voice %d, ends after %d ms quiet)", (unsigned)*n, heard, LISTEN_END_MS);
    return heard && !s_hush ? pcm : NULL;
}

// what a spoken answer meant: 'y' yes, 'n' no, 'e' edit (s_dr has the draft),
// 'c' context (handled / snooze / rule: the item is gone), '?' unclear, 'x' nothing heard
static volatile char s_intent;

static void worker(void *arg)
{
    #define WBUF 16384   // twelve items with whole questions
    char *buf = heap_caps_malloc(WBUF, MALLOC_CAP_SPIRAM);
    job_t j;
    int64_t next_poll = 15000;
    for (;;) {
        if (xQueueReceive(s_q, &j, pdMS_TO_TICKS(500)) != pdTRUE) {
            if ((s_poll_now || now_ms() > next_poll) && sync_connected() && !talk_busy()) {
                s_poll_now = false;
                next_poll = now_ms() + 60000;   // the bridge does the real checking; this is cheap
                int got = request("/watch", HTTP_METHOD_GET, NULL, 0, NULL, 0, buf, WBUF, 6000);
                if (got > 0) parse_summary(buf);
            }
            continue;
        }
        if (j.k != J_ACT && j.k != J_SETTINGS) s_hush = false;   // a new turn
        char path[112];
        switch (j.k) {
        case J_SAY:
            say(j.id, j.arg);
            break;
        case J_DRAFT:
            s_working = true;
            snprintf(path, sizeof(path), "/watch/draft?id=%s", j.id);
            parse_draft(request(path, HTTP_METHOD_POST, NULL, 0, NULL, 0, buf, WBUF, 60000) > 0 ? buf : NULL);
            s_working = false;
            if (!s_dr.failed && j.id[0] != 'c') say(j.id, "draft");   // a reply's draft: Puffs already said it
            break;
        case J_ACT:
            snprintf(path, sizeof(path), "/watch/act?id=%s&a=%s", j.id, j.arg);
            int got = request(path, HTTP_METHOD_POST, NULL, 0, NULL, 0, buf, WBUF, 8000);
            if (!strcmp(j.arg, "done")) { s_hush = false; say(j.id, "done"); }
            if (!strcmp(j.arg, "confirm")) {   // saved? then "Sounds good, I'll take it from here." (owner, 9 Dec)
                cJSON *js = got > 0 ? cJSON_Parse(buf) : NULL;
                bool saved = cJSON_IsTrue(cJSON_GetObjectItem(js, "saved"));
                cJSON_Delete(js);
                ESP_LOGI(TAG, "watch %s: %s", j.id, saved ? "saved" : "not saved");
                s_hush = false;
                say(j.id, saved ? "saved" : "notsaved");
                if (s_confirm_tap) audio_chime(false);   // the conversation ends
                s_confirm_tap = false;
            }
            s_poll_now = true;
            break;
        case J_SETTINGS:
            request("/watch/settings", HTTP_METHOD_POST, j.arg, strlen(j.arg), NULL, 0, buf, WBUF, 8000);
            s_poll_now = true;
            break;
        case J_ASK:     // the card: the pal asks, then listens for the answer
        case J_VOICE: { // the draft: Change (or BOOT)
            bool card = j.k == J_ASK;
            if (!card && !s_cv_on) break;   // the conversation ended meanwhile
            if (card && !strcmp(j.arg, "speak")) say(j.id, "q");
            size_t n = 0;
            const int16_t *pcm = mic_listen(&n);
            if (!pcm) {
                if (!s_hush) s_intent = 'x';
                if (!card) { s_dr.heard[0] = 0; s_dr.failed = false; s_dr.nchanged = -1; s_dr.fresh = true; }
                break;
            }
            uint8_t hdr[44];
            wav_make_header(hdr, CONFIG_PUFFS_SAMPLE_RATE, 1, n * 2);
            snprintf(path, sizeof(path), "/watch/voice?id=%s&mode=%s", j.id, card ? "card" : "draft");
            s_working = true;
            int64_t t0 = now_ms();
            int got = request(path, HTTP_METHOD_POST, hdr, 44, pcm, n * 2, buf, WBUF, 60000);
            s_working = false;
            if (s_hush) break;
            cJSON *js = got > 0 ? cJSON_Parse(buf) : NULL;
            const cJSON *in = cJSON_GetObjectItem(js, "intent");
            const char *intent = cJSON_IsString(in) ? in->valuestring : "unclear";
            const cJSON *hd0 = cJSON_GetObjectItem(js, "heard");
            bool empty = !card && got > 0 && !strcmp(intent, "unclear") && !(cJSON_IsString(hd0) && *hd0->valuestring);
            if (empty) {   // nothing said in the draft: no bubble, nothing said back, stop listening.
                // It used to ask for the line again, and the Mac replayed the last reply
                // (three of the same, 11 Dec 6:16), then listened again for more silence.
                cJSON_Delete(js);
                ESP_LOGI(TAG, "voice: nothing said in the draft (%lld ms): stopped listening", now_ms() - t0);
                // the same as hearing nothing at all: the draft stays, back to its buttons
                s_intent = 'x';
                s_dr.heard[0] = 0; s_dr.failed = false; s_dr.nchanged = -1; s_dr.fresh = true;
                break;
            }
            if (!card) {
                const cJSON *hd = cJSON_GetObjectItem(js, "heard"), *sy = cJSON_GetObjectItem(js, "say");
                strlcpy(s_cv_heard, cJSON_IsString(hd) ? hd->valuestring : "", sizeof(s_cv_heard));
                strlcpy(s_cv_say, cJSON_IsString(sy) ? sy->valuestring : (got > 0 ? "" : "I couldn't reach the Mac."), sizeof(s_cv_say));
                // never leave you with nothing: an older bridge sends no "heard"/"say" (9 Dec)
                if (!*s_cv_say) strlcpy(s_cv_say, !strcmp(intent, "edit") ? "Updated." : "Sorry, I didn't catch that. Try again?", sizeof(s_cv_say));
                s_cv_new = true;
            }
            ESP_LOGI(TAG, "voice: %s (%lld ms on the Mac)", intent, now_ms() - t0);
            if (card && !strcmp(intent, "proposed")) {   // + New watch, or a change: the plan to confirm
                copy_str(s_prop_id, sizeof(s_prop_id), cJSON_GetObjectItem(js, "watch"));
                copy_str(s_prop_plan, sizeof(s_prop_plan), cJSON_GetObjectItem(js, "plan"));
                copy_str(s_prop_heard, sizeof(s_prop_heard), cJSON_GetObjectItem(js, "heard"));
                cJSON_Delete(js);
                ESP_LOGI(TAG, "watch proposed: %s", s_prop_id);
                s_intent = 'p';
                say(s_prop_id, "said");   // the plan, out loud ("... Watch it?")
                break;
            }
            char k = !strcmp(intent, "yes") ? 'y' : !strcmp(intent, "no") ? 'n' : !strcmp(intent, "edit") ? 'e' :
                     !strcmp(intent, "question") ? 'a' :
                     (!strcmp(intent, "handled") || !strcmp(intent, "snooze") || !strcmp(intent, "rule")) ? 'c' : '?';
            if (k == 'e') parse_draft(buf);   // the draft, changed in place
            cJSON_Delete(js);
            if (!card && (k == 'y' || k == 'n')) k = '?';   // in the draft, yes/no means nothing new
            s_intent = k;
            if (card) {
                if (k == 'c' || k == '?') say(j.id, "said");   // "Got it, marked as handled."
                break;
            }
            // the draft: Puffs answers out loud (an edit's short "Updated", a
            // question's answer), then listens again: a back-and-forth like Chat
            if (k != 'c') say(j.id, "said");
            if (k != 'c' && !s_hush && s_cv_on) post_job(J_VOICE, j.id, NULL);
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

static void at(lv_obj_t *o, int cx, int cy) { lv_obj_align(o, LV_ALIGN_CENTER, cx - 233, cy - 233); }
static void hide(lv_obj_t *o, bool h) { if (o) { if (h) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); } }

// pressed: shrinks to ~92%, springs back on release (owner 9 Dec)
// Buttons grow and shrink by their drawn size (transform width/height), not
// by a scale transform: a scaled widget is drawn through an extra layer in
// strips, which tore and clipped its left side mid-bounce (owner, 9 Dec).
// v: size in 1/256 (256 = as built).
static void grow(lv_obj_t *b, int32_t v)
{
    int32_t w = lv_obj_get_width(b), h = lv_obj_get_height(b);
    lv_obj_set_style_transform_width(b, w * (v - 256) / 512, 0);
    lv_obj_set_style_transform_height(b, h * (v - 256) / 512, 0);
}
static void squish_cb(lv_event_t *e)
{
    lv_obj_t *b = lv_event_get_target(e);
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) { lv_anim_delete(b, NULL); grow(b, 225); }   // ~0.88 while held
    else if (c == LV_EVENT_PRESS_LOST) grow(b, 256);
}
static void squish(lv_obj_t *b)
{
    lv_obj_add_event_cb(b, squish_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(b, squish_cb, LV_EVENT_PRESS_LOST, NULL);
}

// a white mic picture (the one on the voice arc), size x size
static lv_obj_t *mic_img(lv_obj_t *parent, int size, float scale)
{
    uint8_t *px = heap_caps_calloc(1, (size_t)size * size * 3, MALLOC_CAP_SPIRAM);
    lv_image_dsc_t *d = heap_caps_calloc(1, sizeof(*d), MALLOC_CAP_SPIRAM);
    lv_obj_t *im = lv_image_create(parent);
    if (!px || !d) return im;
    sprites_mic_glyph_render((uint16_t *)px, px + size * size * 2, size, scale);
    *d = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, .w = size, .h = size, .stride = size * 2 },
        .data_size = (uint32_t)size * size * 3, .data = px,
    };
    lv_image_set_src(im, d);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    return im;
}

// A tap: the button springs back past full size (~1.06) and settles, and
// what it does happens once you've seen that (~220 ms), so the bounce reads
// even when the button goes away (owner 9 Dec)
typedef struct { lv_event_cb_t cb; void *ud; lv_obj_t *b; } bounce_t;
static void bounce_scale(void *o, int32_t v) { grow(o, v); }
static void bounce_fire(lv_timer_t *t)
{
    bounce_t *k = lv_timer_get_user_data(t);
    lv_obj_send_event(k->b, LV_EVENT_READY, NULL);   // the button's own action (below)
}
static void bounce_step(lv_obj_t *b, int32_t from, int32_t to, uint32_t ms, uint32_t delay, lv_anim_path_cb_t path)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, b);
    lv_anim_set_exec_cb(&a, bounce_scale);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_path_cb(&a, path);
    lv_anim_start(&a);
}
static void bounce_free(lv_event_t *e)
{
    bounce_t *k = lv_event_get_user_data(e);
    lv_anim_delete(k->b, bounce_scale);
    heap_caps_free(k);
}
static void bounce_click(lv_event_t *e)
{
    bounce_t *k = lv_event_get_user_data(e);
    lv_anim_delete(k->b, bounce_scale);
    bounce_step(k->b, 225, 271, 120, 0, lv_anim_path_ease_out);       // 0.88 -> 1.06
    bounce_step(k->b, 271, 256, 130, 120, lv_anim_path_ease_in_out);  // settles at 1.0
    lv_timer_t *t = lv_timer_create(bounce_fire, 220, k);
    lv_timer_set_repeat_count(t, 1);
}

static lv_obj_t *button(lv_obj_t *parent, int w, int h, uint32_t color, const char *text, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = box(parent, w, h, LV_RADIUS_CIRCLE, color);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_add_flag(parent, LV_OBJ_FLAG_OVERFLOW_VISIBLE);   // the bounce may grow past its row: don't clip it
    bounce_t *k = heap_caps_calloc(1, sizeof(*k), MALLOC_CAP_SPIRAM);
    if (k) {
        *k = (bounce_t){ cb, ud, b };
        lv_obj_add_event_cb(b, bounce_click, LV_EVENT_CLICKED, k);
        lv_obj_add_event_cb(b, cb, LV_EVENT_READY, ud);
        lv_obj_add_event_cb(b, bounce_free, LV_EVENT_DELETE, k);   // list rows come and go
    } else lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    squish(b);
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
typedef enum { W_NONE, W_CARD, W_DRAFT, W_LIST } wview_t;
static wview_t s_view;
static int s_idx;                  // the card's item
static bool s_chat_draft;          // the draft came from a reply: no "Here's a draft", straight into Change
static char s_cur_id[24];          // the item the card / draft is about
static bool s_changing;            // draft: the mic is open for a change
static int64_t s_flash_until;      // changed words stay yellow until then
static lv_obj_t *s_badge, *s_badge_n, *s_tile_badge, *s_tile_badge_n;
static lv_obj_t *s_card, *s_card_pill, *s_card_q, *s_card_title, *s_card_body;
static lv_obj_t *s_card_you, *s_card_no, *s_card_yes;   // your words (blue), the two buttons
// what the card is about: an item waiting on you, a watch's hit, a watch to
// confirm (Cancel / Watch it), a running watch (Stop / Keep), a new watch
typedef enum { CM_ITEM, CM_HIT, CM_PROPOSE, CM_WATCH, CM_NEW } cmode_t;
static cmode_t s_cm;
static void card_mode(cmode_t m, const char *you, const char *text);
static lv_obj_t *s_draft, *s_dr_head, *s_dr_saved, *s_dr_scroll, *s_dr_subject, *s_dr_body,
                *s_dr_btns, *s_dr_mic, *s_dr_heard, *s_dr_status;
static lv_obj_t *s_dr_conv, *s_dr_ring, *s_dr_glyph, *s_cv_you, *s_cv_pal;
static lv_obj_t *s_dr_typing;
static lv_obj_t *live_lbl;   // your live words bubble this turn   // "writing your draft": three dots in a bubble
static lv_obj_t *s_list;
static lv_obj_t *s_list_strip;

int watch_count(void) { return s_d.count; }
static int64_t s_closed_ms;
bool watch_active(void) { return s_view != W_NONE; }
// closed in the last 400 ms: the finger that closed it isn't a tap on home (no hearts)
bool watch_just_closed(void) { return now_ms() - s_closed_ms < 400; }
bool watch_wants_boot(void) { return s_listening || s_view == W_CARD || (s_view == W_DRAFT && s_dr_body); }
bool watch_speaking(void) { return s_speaking; }
bool watch_listening(void) { return s_listening; }
bool watch_working(void) { return s_working; }

static void close_all(void);
static void show_card(int idx);
static void open_draft(void);
static void show_draft_shell(void);

// ------------------------------------------------------------------ badge
#define BADGE_X 206   // back where it was, level with the start of the listening arc (owner, 10 Dec: layout A)
#define BADGE_Y 39    // the battery % sits on this line, left of it (avatar_badge_beside)
static void badge_cb(lv_event_t *e) { (void)e; watch_open_card(0); }

static void build_badge(void)
{
    // at the top, the arc's width, as far past the arc's top end as the old mic sat past its lower end (owner, 9 Dec)
    s_badge = box(lv_layer_top(), 54, 54, LV_RADIUS_CIRCLE, COL_ORANGE);
    at(s_badge, BADGE_X, BADGE_Y);
    lv_obj_add_flag(s_badge, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(s_badge, 15);   // ~84 px to touch
    lv_obj_add_event_cb(s_badge, badge_cb, LV_EVENT_CLICKED, NULL);
    s_badge_n = label(s_badge, &inter_bold_28, 0xFFFFFF, "0");
    lv_obj_center(s_badge_n);
    hide(s_badge, true);
}

bool watch_badge_hit(int x, int y)
{
    if (!s_badge || lv_obj_has_flag(s_badge, LV_OBJ_FLAG_HIDDEN)) return false;
    int dx = x - BADGE_X, dy = y - BADGE_Y;
    return dx * dx + dy * dy < 42 * 42;
}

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

// ------------------------------------------------------------------ card
static void hush_now(void)   // stop talking and listening, drop what was queued
{
    s_hush = true;
    if (s_q) xQueueReset(s_q);
}

static void remove_current(void)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);   // gone from the queue right away
    for (int i = 0; i < s_d.n; i++)
        if (!strcmp(s_d.items[i].id, s_cur_id)) {
            memmove(&s_d.items[i], &s_d.items[i + 1], (s_d.n - i - 1) * sizeof(witem_t));
            s_d.n--;
            break;
        }
    if (s_d.count > 0) s_d.count--;
    s_d.fresh = true;
    xSemaphoreGive(s_mu);
}

// No: gone, silently and at once (owner, 9 Dec): no readout, back to home
static void card_no_cb(lv_event_t *e)
{
    (void)e;
    ESP_LOGI(TAG, "card: %s (%s)", s_cm == CM_PROPOSE ? "cancel" : s_cm == CM_WATCH ? "stop" : "no", s_cur_id);
    hush_now();
    if (s_cm == CM_PROPOSE) post_job(J_ACT, s_cur_id, "cancel");
    else if (s_cm == CM_WATCH) { post_job(J_ACT, s_cur_id, "stop"); s_poll_now = true; }
    else if (s_cm != CM_NEW) { post_job(J_ACT, s_cur_id, "no"); remove_current(); }
    close_all();
}

static void card_yes_cb(lv_event_t *e)
{
    s_confirm_tap = s_cm == CM_PROPOSE && e;   // a tap: the mic closes without its notes, they follow "Sounds good"
    hush_now();
    if (s_cm == CM_PROPOSE || s_cm == CM_WATCH || s_cm == CM_HIT) {
        ESP_LOGI(TAG, "card: %s (%s)", s_cm == CM_PROPOSE ? "watch it" : s_cm == CM_WATCH ? "keep" : "yes", s_cur_id);
        post_job(J_ACT, s_cur_id, s_cm == CM_PROPOSE ? "confirm" : s_cm == CM_WATCH ? "keep" : "yes");
        if (s_cm == CM_HIT) remove_current();
        s_poll_now = true;
        close_all();
        return;
    }
    if (s_cm == CM_NEW) return;
    ESP_LOGI(TAG, "card: yes (%s): making the draft", s_cur_id);
    open_draft();
}

// swipe up: back to home (owner, 9 Dec). Speech stops, the mic closes with
// its falling beep, and the item stays waiting unless you already chose.
static bool s_sheet_drag;   // a finger-tracked swipe already handled this touch
static void swipe_home(void)
{
    if (s_sheet_drag) return;   // the drag closes it (or springs it back) itself
    ESP_LOGI(TAG, "swiped up: home");
    hush_now();
    close_all();
}

static void card_gesture_cb(lv_event_t *e)
{
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
    if (d == LV_DIR_TOP) { swipe_home(); return; }
    if (d == LV_DIR_LEFT) {   // skip: the next one (it goes to the back of the queue)
        ESP_LOGI(TAG, "card: skipped (%s)", s_cur_id);
        hush_now();
        post_job(J_ACT, s_cur_id, "skip");
        if (s_d.n > 1) show_card((s_idx + 1) % s_d.n); else close_all();
    } else if (d == LV_DIR_BOTTOM || d == LV_DIR_RIGHT) {
        hush_now();
        close_all();
    }
    (void)e;
}

static void build_card(void)
{
    s_card = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_card);
    lv_obj_set_size(s_card, 466, 466);
    lv_obj_add_flag(s_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_card, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s_card, card_gesture_cb, LV_EVENT_GESTURE, NULL);
    s_card_pill = box(s_card, 210, 40, LV_RADIUS_CIRCLE, 0x2C2C2E);
    at(s_card_pill, 233, 52);
    lv_obj_t *l = label(s_card_pill, &inter_semibold_20, 0xFFFFFF, "");
    lv_obj_center(l);
    // the words scroll between the pill and the buttons; No and Yes stay put (owner, 11 Dec 6:02)
    s_card_body = lv_obj_create(s_card);
    lv_obj_remove_style_all(s_card_body);
    lv_obj_set_size(s_card_body, 466, 374 - 80);   // y 80..374: the last line ends at 362, as before, above No and Yes
    lv_obj_set_pos(s_card_body, 0, 80);
    lv_obj_set_flex_flow(s_card_body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_card_body, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_card_body, 12, 0);
    lv_obj_set_style_pad_bottom(s_card_body, 12, 0);
    lv_obj_set_scroll_dir(s_card_body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_card_body, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(s_card_body, LV_OBJ_FLAG_GESTURE_BUBBLE);
    s_card_title = label(s_card_body, &inter_semibold_16, COL_GREY, "");
    s_card_you = label(s_card_body, &inter_regular_26, 0xFFFFFF, "");
    s_card_q = label(s_card_body, &inter_regular_26, 0x000000, "");   // Inter Regular 26 (owner, 11 Dec); Puffs speaks in white bubbles (owner, 9 Dec)
    lv_obj_set_style_bg_color(s_card_q, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_card_q, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_card_q, 22, 0);
    lv_obj_set_style_pad_hor(s_card_q, 16, 0);
    lv_obj_set_style_pad_ver(s_card_q, 10, 0);
    lv_obj_set_width(s_card_q, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(s_card_q, 340, 0);
    lv_label_set_long_mode(s_card_q, LV_LABEL_LONG_MODE_WRAP);
    // your words, as your blue bubble above Puffs' (a watch you're setting up)
    lv_obj_set_style_bg_color(s_card_you, lv_color_hex(0x0A84FF), 0);
    lv_obj_set_style_bg_opa(s_card_you, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_card_you, 22, 0);
    lv_obj_set_style_pad_hor(s_card_you, 16, 0);
    lv_obj_set_style_pad_ver(s_card_you, 10, 0);
    lv_obj_set_width(s_card_you, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(s_card_you, 300, 0);
    lv_label_set_long_mode(s_card_you, LV_LABEL_LONG_MODE_WRAP);
    hide(s_card_you, true);
    s_card_no = button(s_card, 84, 60, COL_NO, "No", card_no_cb, NULL);
    at(s_card_no, 175, 400);
    s_card_yes = button(s_card, 84, 60, COL_YES, "Yes", card_yes_cb, NULL);
    at(s_card_yes, 291, 400);
    hide(s_card, true);
}

// A bubble as wide as its words, up to max_w. LVGL sizes a content-width label's
// height for wrapping at max_width but draws it inside the padding (32 px
// narrower), so a long one lost its last line ("... Want me", owner 11 Dec 6:15):
// past max_w the width is fixed, and the height then matches what's drawn.
static void fit_bubble(lv_obj_t *l, int max_w)
{
    lv_point_t sz;
    lv_text_get_size(&sz, lv_label_get_text(l), lv_obj_get_style_text_font(l, 0), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int pad = lv_obj_get_style_pad_left(l, 0) + lv_obj_get_style_pad_right(l, 0);
    lv_obj_set_width(l, sz.x + pad > max_w ? max_w : LV_SIZE_CONTENT);
}

// The card's look for each kind (display lock held): which buttons, which
// bubbles. Items keep "1 of N - Mail" at the top; nothing else has the pill.
static void card_mode(cmode_t m, const char *you, const char *text)
{
    s_cm = m;
    static const char *const NO[] = { "No", "No", "Cancel", "Stop", "" };
    static const char *const YES[] = { "Yes", "Yes", "Watch it", "Keep", "" };
    int w = m == CM_PROPOSE ? 136 : 96;
    lv_obj_set_width(s_card_no, w);
    lv_obj_set_width(s_card_yes, w);
    at(s_card_no, 233 - w / 2 - 10, 400);
    at(s_card_yes, 233 + w / 2 + 10, 400);
    lv_label_set_text(lv_obj_get_child(s_card_no, 0), NO[m]);
    lv_label_set_text(lv_obj_get_child(s_card_yes, 0), YES[m]);
    hide(s_card_no, m == CM_NEW);
    hide(s_card_yes, m == CM_NEW);
    hide(s_card_pill, m != CM_ITEM);
    hide(s_card_title, m != CM_ITEM && m != CM_HIT);
    lv_label_set_text(s_card_q, text ? text : "");
    fit_bubble(s_card_q, 340);
    hide(s_card_you, !you || !*you);
    if (you && *you) { lv_label_set_text(s_card_you, you); fit_bubble(s_card_you, 300); }
    lv_obj_update_layout(s_card);
    lv_obj_scroll_to_y(s_card_body, 0, LV_ANIM_OFF);   // the start of the words; swipe up within for the rest
}

static void show_card(int idx)
{
    if (!s_card) build_card();
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (idx >= s_d.n) idx = 0;
    s_idx = idx;
    static witem_t it;   // too big for the stack now (the whole question)
    it = s_d.items[idx];
    int n = s_d.n;
    xSemaphoreGive(s_mu);
    snprintf(s_cur_id, sizeof(s_cur_id), "%s", it.id);
    lv_label_set_text_fmt(lv_obj_get_child(s_card_pill, 0), "%d of %d - %s", idx + 1, n, it.source);
    lv_label_set_text(s_card_title, it.title);
    card_mode(!strcmp(it.kind, "hit") ? CM_HIT : CM_ITEM, NULL, it.question);
    hide(s_card, false);
    hide(s_list, true);
    s_view = W_CARD;
    s_intent = 0;
    post_job(J_ASK, it.id, "speak");   // the pal asks, then listens for the answer (chime, mic, bars)
}

// a watch's card (display lock held): + New watch, or tapping one in the list
static void open_watch_card(cmode_t m, const char *id, const char *text)
{
    if (!s_card) build_card();
    snprintf(s_cur_id, sizeof(s_cur_id), "%s", id);
    card_mode(m, NULL, text);
    if (s_view == W_LIST) { hide(s_list, true); hide(s_list_strip, true); avatar_cover(false); }
    nav_home();
    hide(s_card, false);
    s_view = W_CARD;
    s_intent = 0;
    post_job(J_ASK, id, "speak");   // the pal says it, then listens (the pulsing mic, no arc)
}

// After a reply on home that set up a watch: your words, the plan, Cancel and
// Watch it; the mic stays open for "yes", "no" or "check it hourly"
void watch_propose(const char *id, const char *heard, const char *plan)
{
    nav_home();   // asked in Messages: the card closed at once behind it, with no buttons to tap (owner, 9 Dec)
    bsp_display_lock(-1);
    if (!s_card) build_card();
    snprintf(s_cur_id, sizeof(s_cur_id), "%s", id);
    card_mode(CM_PROPOSE, heard, plan);
    hide(s_card, false);
    hide(s_list, true);
    s_view = W_CARD;
    s_intent = 0;
    bsp_display_unlock();
    s_quiet_next = true;   // a follow-up turn: no chime
    post_job(J_ASK, id, "");   // already said on home: just listen
    ESP_LOGI(TAG, "watch to confirm: %s", id);
}

// An email draft Puffs wrote in a reply (owner, 11 Dec): the Watching draft
// screen over whatever is open, the text to read (never spoken), then the mic
// for changes: each one revises the same draft, until "looks good" or a swipe
void watch_open_draft(const char *id)
{
    bsp_display_lock(-1);
    if (s_view == W_LIST) { hide(s_list, true); avatar_cover(false); }
    if (s_view == W_CARD) hide(s_card, true);
    snprintf(s_cur_id, sizeof(s_cur_id), "%s", id);
    s_idx = -1;
    s_chat_draft = true;
    open_draft();
    bsp_display_unlock();
    ESP_LOGI(TAG, "draft from a reply: %s", id);
}

void watch_open_card(int index)
{
    if (s_d.n == 0) return;
    bsp_display_lock(-1);
    if (s_view == W_LIST) { hide(s_list, true); avatar_cover(false); }
    nav_home();
    show_card(index);
    bsp_display_unlock();
    ESP_LOGI(TAG, "card: item %d of %d", index + 1, s_d.n);
}

// ------------------------------------------------------------------ draft
static void dr_mic_cb(lv_event_t *e);
static void ring_tick(lv_timer_t *tm);
static void dr_change_cb(lv_event_t *e)
{
    (void)e;
    if (s_changing || s_working) return;
    s_changing = true;
    s_cv_on = true;
    s_cv_chimed = false;   // a new conversation: the rising notes once
    // a conversation like Chat over the draft: it dims to ~20% once the first
    // bubble shows (owner, 11 Dec: the draft itself is what you want to read first)
    lv_obj_clean(s_dr_conv);
    s_cv_you = s_cv_pal = NULL;
    live_lbl = NULL;
    s_rv_you.lbl = s_rv_pal.lbl = NULL;
    s_pal_wait = false;
    s_cv_new = false;
    hide(s_dr_conv, false);
    hide(s_dr_btns, true);
    hide(s_dr_mic, false);
    hide(s_dr_heard, true);
    lv_label_set_text(s_dr_status, "");
    lv_label_set_text(s_dr_saved, "Say a change - swipe right when done");   // the way out, on screen (owner, 11 Dec)
    post_job(J_VOICE, s_cur_id, NULL);
}

static void dr_mic_cb(lv_event_t *e)
{
    (void)e;
    if (!s_changing || s_listening || s_working || s_speaking) return;
    post_job(J_VOICE, s_cur_id, NULL);   // another turn
}

static void dr_good_cb(lv_event_t *e)
{
    (void)e;
    if (s_changing || s_working) return;
    ESP_LOGI(TAG, "draft: looks good (%s)", s_cur_id);
    post_job(J_ACT, s_cur_id, "done");
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (int i = 0; i < s_d.n; i++)
        if (!strcmp(s_d.items[i].id, s_cur_id)) {
            memmove(&s_d.items[i], &s_d.items[i + 1], (s_d.n - i - 1) * sizeof(witem_t));
            s_d.n--;
            break;
        }
    if (s_d.count > 0) s_d.count--;
    s_d.fresh = true;
    xSemaphoreGive(s_mu);
    close_all();   // no hearts here: the tap was on the button, not home (owner 9 Dec)
}

static void dr_gesture_cb(lv_event_t *e)
{
    (void)e;
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
    // while you talk about the draft, an upward flick is you reading it, not
    // leaving (owner, 11 Dec: it closed 1 s after opening); right or down closes
    if (d == LV_DIR_TOP && !s_changing) swipe_home();   // the draft stays in your drafts
    else if (d == LV_DIR_RIGHT || d == LV_DIR_BOTTOM) {
        if (s_changing) { ESP_LOGI(TAG, "draft: swiped away mid-conversation"); hush_now(); }
        close_all();
    }
}

static void build_draft(void)
{
    s_draft = box(lv_layer_top(), 466, 466, 0, 0x000000);
    lv_obj_add_flag(s_draft, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_draft, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s_draft, dr_gesture_cb, LV_EVENT_GESTURE, NULL);
    s_dr_head = label(s_draft, &inter_semibold_20, 0xFFFFFF, "Draft");
    at(s_dr_head, 233, 42);
    s_dr_saved = label(s_draft, &inter_semibold_16, COL_GREY, "");
    at(s_dr_saved, 233, 68);
    s_dr_scroll = lv_obj_create(s_draft);
    lv_obj_remove_style_all(s_dr_scroll);
    lv_obj_set_size(s_dr_scroll, 370, 250);
    at(s_dr_scroll, 233, 216);
    lv_obj_set_flex_flow(s_dr_scroll, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_dr_scroll, 8, 0);
    lv_obj_set_scroll_dir(s_dr_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_dr_scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(s_dr_scroll, LV_OBJ_FLAG_GESTURE_BUBBLE);
    s_dr_subject = label(s_dr_scroll, &inter_semibold_20, COL_GREY, "");
    lv_obj_set_width(s_dr_subject, 370);
    lv_label_set_long_mode(s_dr_subject, LV_LABEL_LONG_MODE_WRAP);
    s_dr_body = label(s_dr_scroll, &inter_regular_26, 0xFFFFFF, "");
    lv_obj_set_width(s_dr_body, 370);
    lv_label_set_long_mode(s_dr_body, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_recolor(s_dr_body, true);
    s_dr_heard = label(s_draft, &inter_regular_26, COL_ORANGE, "");
    lv_obj_set_width(s_dr_heard, 340);
    lv_obj_set_style_text_align(s_dr_heard, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_dr_heard, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(s_dr_heard, 56);   // two lines at most, its own band above the mic
    lv_label_set_long_mode(s_dr_heard, LV_LABEL_LONG_MODE_DOTS);
    at(s_dr_heard, 233, 280);
    s_dr_status = label(s_draft, &inter_semibold_16, COL_GREY, "");
    at(s_dr_status, 233, 326);
    s_dr_btns = box(s_draft, 300, 60, 0, 0x000000);
    lv_obj_set_style_bg_opa(s_dr_btns, LV_OPA_TRANSP, 0);
    at(s_dr_btns, 233, 396);
    lv_obj_t *ch = button(s_dr_btns, 140, 56, COL_PURPLE, "", dr_change_cb, NULL);
    lv_obj_t *chm = mic_img(ch, 30, 0.8f);   // the mic from the voice arc, not a music note
    lv_obj_t *chl = label(ch, &inter_semibold_20, 0xFFFFFF, "Change");
    lv_obj_align(chm, LV_ALIGN_LEFT_MID, 14, 0);
    lv_obj_align(chl, LV_ALIGN_LEFT_MID, 46, 0);
    lv_obj_align(ch, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *ok = button(s_dr_btns, 150, 56, COL_YES, "Looks good", dr_good_cb, NULL);
    lv_obj_set_style_text_font(lv_obj_get_child(ok, 0), &inter_semibold_20, 0);
    lv_obj_align(ok, LV_ALIGN_RIGHT_MID, 0, 0);
    // while the first draft is written (10-20 s): a bubble of three dots that
    // rise and glow in turn, like someone typing (owner 9 Dec: not left in the dark)
    s_dr_typing = nav_typing_bubble(s_draft, false);   // Chat's own typing bubble
    at(s_dr_typing, 233, 216);
    hide(s_dr_typing, true);
    // the conversation, Chat style: your words in blue on the right, Puffs on the left
    s_dr_conv = lv_obj_create(s_draft);
    lv_obj_remove_style_all(s_dr_conv);
    lv_obj_set_size(s_dr_conv, 390, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(s_dr_conv, 258, 0);   // 88..346 at most, then it scrolls
    lv_obj_align(s_dr_conv, LV_ALIGN_BOTTOM_MID, 0, -(466 - 346));   // its bottom stays just above the mic
    lv_obj_set_flex_flow(s_dr_conv, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(s_dr_conv, NAV_TAIL_OUT + 2, 0);   // room for the tails
    lv_obj_set_style_pad_row(s_dr_conv, 10, 0);
    lv_obj_set_scroll_dir(s_dr_conv, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_dr_conv, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(s_dr_conv, LV_OBJ_FLAG_GESTURE_BUBBLE);
    hide(s_dr_conv, true);
    // one thin ring round the mic while it listens (owner 9 Dec: small, just "it's listening")
    s_dr_ring = lv_obj_create(s_draft);
    lv_obj_remove_style_all(s_dr_ring);
    lv_obj_set_size(s_dr_ring, 96 + 16, 96 + 16);
    lv_obj_set_style_radius(s_dr_ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_dr_ring, 3, 0);
    lv_obj_set_style_border_color(s_dr_ring, lv_color_hex(COL_PURPLE), 0);
    lv_obj_set_style_border_opa(s_dr_ring, LV_OPA_60, 0);
    lv_obj_remove_flag(s_dr_ring, LV_OBJ_FLAG_CLICKABLE);
    at(s_dr_ring, 233, 400);
    hide(s_dr_ring, true);
    lv_timer_create(ring_tick, 33, NULL);
    s_dr_mic = box(s_draft, 96, 96, LV_RADIUS_CIRCLE, COL_PURPLE);
    at(s_dr_mic, 233, 400);
    lv_obj_add_flag(s_dr_mic, LV_OBJ_FLAG_CLICKABLE);   // not listening: tap to talk again
    lv_obj_add_event_cb(s_dr_mic, dr_mic_cb, LV_EVENT_CLICKED, NULL);
    squish(s_dr_mic);
    s_dr_glyph = mic_img(s_dr_mic, 60, 1.6f);
    lv_obj_center(s_dr_glyph);
    hide(s_dr_mic, true);
    hide(s_draft, true);
}

static void show_draft_shell(void)
{
    if (!s_draft) build_draft();
    hide(s_card, true);
    hide(s_draft, false);
    avatar_cover(true);
    s_view = W_DRAFT;
    s_changing = false;
    s_cv_on = false;
    char head[80];
    xSemaphoreTake(s_mu, portMAX_DELAY);
    snprintf(head, sizeof(head), "Draft - to %s", s_idx >= 0 && s_idx < s_d.n && *s_d.items[s_idx].to ? s_d.items[s_idx].to : "...");
    xSemaphoreGive(s_mu);
    lv_label_set_text(s_dr_head, head);
    lv_label_set_text(s_dr_saved, "Writing your draft...");
    hide(s_dr_typing, false);
    lv_label_set_text(s_dr_subject, "");
    lv_label_set_text(s_dr_body, "");
    lv_label_set_text(s_dr_status, "");
    lv_obj_set_style_opa(s_dr_scroll, LV_OPA_COVER, 0);
    lv_obj_set_height(s_dr_scroll, 250);
    at(s_dr_scroll, 233, 216);
    hide(s_dr_btns, true);
    hide(s_dr_mic, true);
    hide(s_dr_heard, true);
}

static void open_draft(void)
{
    show_draft_shell();
    heap_caps_free(s_dr.body);
    s_dr.body = NULL;
    post_job(J_DRAFT, s_cur_id, NULL);
}

// the body with the changed words in yellow (word index = whitespace-separated)
static void render_body(bool flash)
{
    if (!s_dr.body) return;
    if (!flash || s_dr.nchanged <= 0) { lv_label_set_text(s_dr_body, s_dr.body); return; }
    size_t cap = strlen(s_dr.body) + s_dr.nchanged * 12 + 16;
    char *out = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!out) { lv_label_set_text(s_dr_body, s_dr.body); return; }
    size_t o = 0;
    int word = -1;
    int in = 0;   // 0 between words, 1 in a word, 2 in a changed (yellow) word
    for (const char *p = s_dr.body; *p && o + 12 < cap; p++) {
        bool sp = *p == ' ' || *p == '\n' || *p == '\t';
        if (!sp && !in) {
            word++;
            bool ch = false;
            for (int k = 0; k < s_dr.nchanged; k++) if (s_dr.changed[k] == word) { ch = true; break; }
            if (ch) { memcpy(out + o, "#FFD60A ", 8); o += 8; }
            in = ch ? 2 : 1;
        }
        if (sp && in) {
            if (in == 2) out[o++] = '#';
            in = 0;
        }
        out[o++] = *p;
    }
    if (in == 2) out[o++] = '#';
    out[o] = 0;
    lv_label_set_text(s_dr_body, out);
    heap_caps_free(out);
}

static void draft_result(void)
{
    s_dr.fresh = false;
    hide(s_dr_typing, true);
    if (s_view != W_DRAFT) return;
    if (s_changing && s_dr.nchanged >= 0 && !s_dr.failed) {   // an edit mid-conversation: the draft changes under it
        lv_label_set_text_fmt(s_dr_saved, "Updated in %s drafts - just now", *s_dr.where ? s_dr.where : "Gmail");
        render_body(true);
        s_flash_until = now_ms() + 2500;
        return;
    }
    if (s_changing) {   // the conversation is over (nothing more said): back to the buttons
        s_changing = false;
    s_cv_on = false;
        hide(s_dr_mic, true);
        hide(s_dr_conv, true);
        hide(s_dr_btns, false);
        lv_obj_set_style_opa(s_dr_scroll, LV_OPA_COVER, 0);
        lv_obj_set_height(s_dr_scroll, 250);
        at(s_dr_scroll, 233, 216);
        hide(s_dr_heard, true);
        if (s_dr.failed) {
            lv_label_set_text(s_dr_status, "Couldn't update it. Try again?");
        } else if (s_dr.nchanged < 0) {
            lv_label_set_text(s_dr_status, "");   // nothing said: the beep was enough
            hide(s_dr_heard, true);
        } else {
            lv_label_set_text_fmt(s_dr_saved, "Updated in %s drafts - just now", *s_dr.where ? s_dr.where : "Gmail");
            lv_label_set_text(s_dr_status, "");
            render_body(true);
            s_flash_until = now_ms() + 2500;
            lv_obj_scroll_to_y(s_dr_scroll, 0, LV_ANIM_ON);
        }
        return;
    }
    if (s_dr.failed || !s_dr.body) {
        lv_label_set_text(s_dr_saved, "The Mac couldn't make the draft");
        hide(s_dr_btns, true);
        return;
    }
    lv_label_set_text_fmt(s_dr_head, "Draft - to %s", *s_dr.to ? s_dr.to : "...");
    lv_label_set_text_fmt(s_dr_saved, "Saved to %s drafts", *s_dr.where ? s_dr.where : "Gmail");
    lv_label_set_text(s_dr_subject, s_dr.subject);
    render_body(false);
    hide(s_dr_btns, false);
    ESP_LOGI(TAG, "draft shown (%u chars)", (unsigned)strlen(s_dr.body));
    if (s_chat_draft) {   // asked for by voice: straight into the back-and-forth (say a change, or swipe away)
        s_chat_draft = false;
        dr_change_cb(NULL);
    }
}

// ------------------------------------------------------------------ list (the Watching app)
static void list_row_cb(lv_event_t *e) { watch_open_card((int)(intptr_t)lv_event_get_user_data(e)); }
static void open_watch_card(cmode_t m, const char *id, const char *text);
static void watch_row_cb(lv_event_t *e)   // tap a watch: the pal says how it's going; Stop or Keep
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    char id[16], st[168];
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool ok = i < s_d.nw;
    if (ok) { strlcpy(id, s_d.watches[i].id, sizeof(id)); strlcpy(st, s_d.watches[i].status, sizeof(st)); }
    xSemaphoreGive(s_mu);
    if (!ok) return;
    ESP_LOGI(TAG, "watch tapped: %s", id);
    open_watch_card(CM_WATCH, id, st);
}
static void new_watch_cb(lv_event_t *e)
{
    (void)e;
    ESP_LOGI(TAG, "+ New watch");
    open_watch_card(CM_NEW, "new", "What should I keep an eye on?");
}
static int s_list_page;   // 0: what's waiting, 1: Watching settings
static void list_fill(void);
static void list_gesture_cb(lv_event_t *e)
{
    (void)e;
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
    if (d == LV_DIR_TOP) swipe_home();
    else if (d == LV_DIR_RIGHT && s_list_page) { s_list_page = 0; list_fill(); }   // back one level
    else if (d == LV_DIR_RIGHT || d == LV_DIR_LEFT) close_all();
}
// the list scrolls, so its swipe-up-home lives in a strip along the bottom
static lv_obj_t *s_list_strip;
static void list_switch_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    const char *key = lv_event_get_user_data(e);
    char js[48];
    snprintf(js, sizeof(js), "{\"%s\": %s}", key, lv_obj_has_state(sw, LV_STATE_CHECKED) ? "true" : "false");
    post_job(J_SETTINGS, NULL, js);
}

// Muse-style pages (owner, 9 Dec): plain black, edge to edge with a little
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
static lv_obj_t *row(lv_obj_t *parent, int h)
{
    lv_obj_t *r = box(parent, 466, h, 0, 0x000000);
    lv_obj_add_flag(r, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    return r;
}
static void page_title(lv_obj_t *parent, const char *text, bool back)
{
    lv_obj_t *h = box(parent, 466, 64, 0, 0x000000);
    lv_obj_add_flag(h, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_t *l = label(h, &inter_bold_28, 0xF2F2F2, text);
    lv_obj_center(l);
    if (back) {   // back one level: a big grey chevron (60 px to tap)
        lv_obj_t *b = box(h, 60, 60, 0, 0x000000);
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_align_to(b, l, LV_ALIGN_OUT_LEFT_MID, -4, 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, list_page_cb, LV_EVENT_CLICKED, (void *)(intptr_t)0);
        lv_obj_t *c = label(b, &lv_font_montserrat_28, 0xA0A0A0, LV_SYMBOL_LEFT);
        lv_obj_center(c);
    }
}
static void caption(lv_obj_t *parent, const char *text)
{
    lv_obj_t *h = box(parent, 466, 36, 0, 0x000000);
    lv_obj_add_flag(h, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_t *l = label(h, &inter_semibold_16, 0x8A8A8A, text);
    lv_obj_set_style_text_letter_space(l, 2, 0);
    lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, W_PAD + 4, -6);
}
static lv_obj_t *two_lines(lv_obj_t *r, int x, const char *name, const char *sub, int w)
{
    lv_obj_t *l = label(r, &inter_regular_26, 0xECECEC, name);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(l, sub ? LV_ALIGN_TOP_LEFT : LV_ALIGN_LEFT_MID, x, sub ? 8 : 0);
    // one line each: DOTS needs a set height, or the label wraps and grows
    // up over the title (owner's photo, 9 Dec)
    lv_obj_set_height(l, lv_font_get_line_height(&inter_regular_26));
    if (sub) {
        lv_obj_t *s2 = label(r, &inter_semibold_16, 0x8A8A8A, sub);
        lv_obj_set_width(s2, w);
        lv_obj_set_height(s2, lv_font_get_line_height(&inter_semibold_16));
        lv_label_set_long_mode(s2, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(s2, LV_ALIGN_BOTTOM_LEFT, x, -8);
    }
    return l;
}
// a watch: its title, then up to two grey lines under it; the row grows to fit
static void watch_lines(lv_obj_t *r, int x, const char *name, const char *sub, int w)
{
    int th = lv_font_get_line_height(&inter_regular_26), sh = lv_font_get_line_height(&inter_semibold_16);
    lv_obj_t *l = label(r, &inter_regular_26, 0xECECEC, name);
    lv_obj_set_size(l, w, th);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, x, 10);
    lv_obj_t *s2 = label(r, &inter_semibold_16, 0x8A8A8A, sub ? sub : "");
    lv_obj_set_width(s2, w);
    lv_obj_update_layout(s2);
    int lines = lv_obj_get_height(s2) > sh + 2 ? 2 : 1;
    lv_obj_set_height(s2, sh * lines);
    lv_label_set_long_mode(s2, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(s2, LV_ALIGN_TOP_LEFT, x, 10 + th + 2);
    lv_obj_set_height(r, 10 + th + 2 + sh * lines + 12);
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

static void list_fill(void)
{
    lv_obj_clean(s_list);
    char t[96], a[24];
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (s_list_page == 0) {
        page_title(s_list, "Watching", false);
        snprintf(t, sizeof(t), "WAITING ON YOU - %d", s_d.count);
        caption(s_list, t);
        if (s_d.n == 0) {
            lv_obj_t *r = row(s_list, 64);
            two_lines(r, W_PAD + 4, "Nothing right now", NULL, 400);
            lv_obj_set_style_text_color(lv_obj_get_child(r, 0), lv_color_hex(0x8A8A8A), 0);
        }
        for (int i = 0; i < s_d.n; i++) {
            witem_t *w = &s_d.items[i];
            lv_obj_t *r = row(s_list, 72);
            lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(r, list_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            lv_obj_t *dot = box(r, 10, 10, LV_RADIUS_CIRCLE, 0xFF9F0A);
            lv_obj_align(dot, LV_ALIGN_LEFT_MID, W_PAD + 10, 0);
            snprintf(t, sizeof(t), "%s - %s", w->source, age_text(w->age, a, sizeof(a)));
            two_lines(r, W_PAD + 46, w->title, t, 340);
            chevron(r);
        }
        // your own watches (owner, 9 Dec): grey dots, the latest in grey, then + New watch
        snprintf(t, sizeof(t), "KEEPING AN EYE ON - %d", s_d.nw);
        caption(s_list, t);
        for (int i = 0; i < s_d.nw; i++) {
            wwatch_t *w = &s_d.watches[i];
            lv_obj_t *r = row(s_list, 72);
            lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(r, watch_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            watch_lines(r, W_PAD + 46, w->title, w->line, 300);
            lv_obj_t *dot = box(r, 10, 10, LV_RADIUS_CIRCLE, 0x8E8E93);   // level with the title
            lv_obj_align(dot, LV_ALIGN_TOP_LEFT, W_PAD + 10, 10 + (lv_font_get_line_height(&inter_regular_26) - 10) / 2);
            chevron(r);
        }
        {
            lv_obj_t *r = row(s_list, 64);
            lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(r, new_watch_cb, LV_EVENT_CLICKED, NULL);
            lv_obj_t *ic = label(r, &lv_font_montserrat_28, 0x0A84FF, LV_SYMBOL_PLUS);
            lv_obj_align(ic, LV_ALIGN_LEFT_MID, W_PAD + 2, 0);
            lv_obj_t *l = label(r, &inter_regular_26, 0x0A84FF, "New watch");
            lv_obj_align(l, LV_ALIGN_LEFT_MID, W_PAD + 46, 0);
        }
        if (s_d.nd) {
            caption(s_list, "DRAFTS");
            for (int i = 0; i < s_d.nd; i++) {
                wdraft_t *d = &s_d.drafts[i];
                lv_obj_t *r = row(s_list, 72);
                lv_obj_t *ic = label(r, &lv_font_montserrat_28, W_ICON, LV_SYMBOL_ENVELOPE);
                lv_obj_align(ic, LV_ALIGN_LEFT_MID, W_PAD, 0);
                snprintf(t, sizeof(t), "to %s - %s - %s", d->to, d->done ? "ready to send" : "in drafts", age_text(d->age, a, sizeof(a)));
                two_lines(r, W_PAD + 46, d->title, t, 360);
            }
        }
        lv_obj_t *r = row(s_list, 72);
        lv_obj_set_style_margin_top(r, 10, 0);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, list_page_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);
        lv_obj_t *ic = label(r, &lv_font_montserrat_28, W_ICON, LV_SYMBOL_SETTINGS);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, W_PAD, 0);
        two_lines(r, W_PAD + 46, "Watching settings", NULL, 300);
        chevron(r);
    } else {
        page_title(s_list, "Watch", true);
        toggle_row(s_list, LV_SYMBOL_ENVELOPE, "Mail", "Your inboxes", s_d.mail, "mail");
        toggle_row(s_list, LV_SYMBOL_LIST, "To-do list", "Lists/To-Do", s_d.todo, "todo");
        snprintf(t, sizeof(t), "%d made", s_d.nd);
        toggle_row(s_list, LV_SYMBOL_EDIT, "Drafts", t, s_d.drafts_on, "drafts");
        lv_obj_t *r = row(s_list, 72);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, every_cycle_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *ic = label(r, &lv_font_montserrat_28, W_ICON, LV_SYMBOL_REFRESH);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, W_PAD, 0);
        if (s_d.last_check >= 0) snprintf(t, sizeof(t), "Last check %s", age_text(s_d.last_check, a, sizeof(a)));
        else snprintf(t, sizeof(t), "Not checked yet");
        two_lines(r, W_PAD + 46, "How often", t, 220);
        snprintf(t, sizeof(t), "%d min", s_d.every);
        lv_obj_t *v = label(r, &inter_regular_26, 0x9A9A9A, t);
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
    nav_theme(s_list);   // black text on white in light mode
}

void watch_open_list(void)
{
    bsp_display_lock(-1);
    if (!s_list) {
        s_list = box(lv_layer_top(), 466, 466, 0, 0x000000);
        lv_obj_add_flag(s_list, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC);
        lv_obj_remove_flag(s_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(s_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_top(s_list, 40, 0);
        lv_obj_set_style_pad_bottom(s_list, 90, 0);
        lv_obj_set_style_pad_row(s_list, 0, 0);
        lv_obj_add_event_cb(s_list, list_gesture_cb, LV_EVENT_GESTURE, NULL);
        s_list_strip = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(s_list_strip);
        lv_obj_set_size(s_list_strip, 466, 66);
        lv_obj_set_pos(s_list_strip, 0, 400);
        lv_obj_add_flag(s_list_strip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(s_list_strip, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(s_list_strip, list_gesture_cb, LV_EVENT_GESTURE, NULL);
        lv_obj_t *bar = box(s_list_strip, 90, 4, 2, 0x8A8A8A);   // home bar
        lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 22);
    }
    hide(s_list_strip, false);
    lv_obj_move_foreground(s_list_strip);
    s_list_page = 0;
    list_fill();
    lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);
    hide(s_list, false);
    hide(s_card, true);
    hide(s_draft, true);
    avatar_cover(true);
    s_view = W_LIST;
    s_poll_now = true;
    bsp_display_unlock();
    ESP_LOGI(TAG, "Watching opened: %d waiting", s_d.count);
}

// ---------------------------------------------------- swipe away, finger-tracked
// Like the app drawer and Chat (owner, 9 Dec): from the bottom of a card,
// draft or the list the page follows the finger up, then springs off to home
// or back, with the same physics (gesture_physics.c). Polled from watch_tick,
// so buttons and scrolling underneath keep their own touches.
static float s_sw_y;   // the page's offset, px (0 = in place, -466 = gone)
static lv_obj_t *view_root(void)
{
    return s_view == W_CARD ? s_card : s_view == W_DRAFT ? s_draft : s_view == W_LIST ? s_list : NULL;
}
static void sw_apply(void *o, int32_t v)
{
    (void)o;
    s_sw_y = v;
    lv_obj_t *r = view_root();
    if (r) lv_obj_set_style_translate_y(r, v & ~1, 0);
    if (s_view == W_LIST && s_list_strip) lv_obj_set_style_translate_y(s_list_strip, v & ~1, 0);
}
static void sw_done_close(void *o)
{
    (void)o;
    lv_obj_t *r = view_root();
    ESP_LOGI(TAG, "swiped away: home");
    hush_now();
    close_all();
    if (r) lv_obj_set_style_translate_y(r, 0, 0);
    if (s_list_strip) lv_obj_set_style_translate_y(s_list_strip, 0, 0);
    s_sw_y = 0;
}
static void sw_done_back(void *o)
{
    (void)o;
    if (s_view == W_DRAFT || s_view == W_LIST) avatar_cover(true);   // nothing to show underneath again
}
static void swipe_tick(void)
{
    static bool down, active;
    static lv_point_t p0;
    static gp_tracker_t tr;
    lv_indev_t *in = lv_indev_get_next(NULL);
    while (in && lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) in = lv_indev_get_next(in);
    if (!in || s_view == W_NONE) { down = active = false; return; }
    lv_point_t p;
    lv_indev_get_point(in, &p);
    bool pressed = lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED;
    uint32_t t = lv_tick_get();
    if (pressed && !down) {   // a new touch: like Messages, from anywhere (owner, 9 Dec)
        down = true;
        active = false;
        p0 = p;
        s_sheet_drag = false;
        gp_track_reset(&tr);
        gp_track(&tr, t, p.y);
        // the list scrolls first: the swipe takes over once it's at its end
        // (the draft keeps its bottom edge: its text scrolls and has buttons)
        bool ours = s_view == W_CARD || (s_view == W_LIST && lv_obj_get_scroll_bottom(s_list) <= 2) || p.y >= 360;
        if (!ours) down = false, s_sheet_drag = false;   // not ours; wait for the release
        if (!down) { active = false; down = true; p0.y = -1000; }
        return;
    }
    if (pressed && down) {
        if (p0.y < 0) return;   // a touch that started higher up
        gp_track(&tr, t, p.y);
        int dy = p.y - p0.y, dx = p.x - p0.x;
        if (!active && dy < -12 && LV_ABS(dy) > LV_ABS(dx)) {
            active = s_sheet_drag = true;
            gp_spring_stop(&s_sw_y);
            avatar_cover(false);   // the pal shows underneath as the page lifts
            lv_indev_reset(in, NULL);   // the button under the finger gets PRESS_LOST, not a click
        }
        if (active) sw_apply(NULL, dy < 0 ? dy : 0);
        return;
    }
    if (!pressed && down) {
        down = false;
        if (!active) return;
        active = false;
        float v = gp_velocity(&tr);
        bool gone = gp_project(s_sw_y, v) < -233;
        gp_spring(&s_sw_y, sw_apply, gone ? sw_done_close : sw_done_back, s_sw_y, gone ? -466 : 0, v, 0.40f, 0.90f);
    }
}

static void close_all(void)
{
    hide(s_card, true);
    hide(s_draft, true);
    hide(s_list, true);
    if (s_list_strip) hide(s_list_strip, true);
    if (s_view == W_DRAFT || s_view == W_LIST) avatar_cover(false);
    s_view = W_NONE;
    s_changing = false;
    s_cv_on = false;
    s_closed_ms = now_ms();
}

// ------------------------------------------------------------------ voice
void watch_boot(void)
{
    if (s_listening) { s_boot_stop = true; return; }   // a second press stops listening (owner, 9 Dec)
    if (s_working) return;
    if (s_view == W_CARD) {
        s_intent = 0;
        post_job(J_ASK, s_cur_id, "");   // listen again (no question this time)
    } else if (s_view == W_DRAFT && s_dr.body && !s_changing) {
        bsp_display_lock(-1);
        dr_change_cb(NULL);
        bsp_display_unlock();
    }
}

// ------------------------------------------------------------------ tick
// a Chat-style bubble in the draft conversation; returns its label
static lv_obj_t *cv_bubble(const char *text, bool you)
{
    lv_obj_set_style_opa(s_dr_scroll, 51, 0);   // the draft steps back under the conversation
    lv_obj_t *row = lv_obj_create(s_dr_conv);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, you ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *b = box(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 20, you ? 0x0A84FF : 0x262628);
    lv_obj_set_style_max_width(b, 300, 0);
    lv_obj_set_style_pad_hor(b, 14, 0);
    lv_obj_set_style_pad_ver(b, 9, 0);
    lv_obj_t *l = label(b, &inter_semibold_20, 0xFFFFFF, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(l, 300 - 28, 0);
    // the iMessage tail at the bottom corner, toward whoever's speaking
    lv_obj_add_flag(row, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    const lv_image_dsc_t *td = nav_tail(you ? 0x0A84FF : 0x262628, 20, !you);
    if (td) {
        lv_obj_t *tail = lv_image_create(row);
        lv_obj_remove_flag(tail, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(tail, LV_OBJ_FLAG_FLOATING);
        lv_image_set_src(tail, td);
        lv_obj_align(tail, you ? LV_ALIGN_BOTTOM_RIGHT : LV_ALIGN_BOTTOM_LEFT, you ? NAV_TAIL_OUT : -NAV_TAIL_OUT, 0);
        lv_obj_move_to_index(tail, 0);   // behind the bubble: it never covers the text
    }
    lv_obj_update_layout(s_dr_conv);
    lv_obj_scroll_to_y(s_dr_conv, LV_COORD_MAX, LV_ANIM_ON);   // newest at the bottom
    return l;
}

// a row holding Chat's typing bubble: blue on the right while you talk, grey on the left while Puffs thinks
static lv_obj_t *cv_typing(bool you)
{
    lv_obj_t *row = lv_obj_create(s_dr_conv);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, you ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
    nav_typing_bubble(row, you);
    lv_obj_update_layout(s_dr_conv);
    lv_obj_scroll_to_y(s_dr_conv, LV_COORD_MAX, LV_ANIM_ON);
    return row;
}

// Words appear one at a time at a steady pace, like home, whatever size the
// pieces arrive in (the Mac's rough pass every ~1 s, or a whole answer).
static bool reveal_step(reveal_t *r, const char *src, int upto, int gap_ms)
{
    if (r->lbl && !lv_obj_is_valid(r->lbl)) r->lbl = NULL;
    if (!r->lbl || r->shown >= upto || now_ms() < r->next) return false;
    int n = r->shown;
    while (n < upto && src[n] == ' ') n++;
    while (n < upto && src[n] != ' ') n++;
    char buf[sizeof(s_cv_say)];
    int k = n < (int)sizeof(buf) - 1 ? n : (int)sizeof(buf) - 1;
    memcpy(buf, src, k);
    buf[k] = 0;
    lv_label_set_text(r->lbl, buf);
    r->shown = n;
    r->next = now_ms() + gap_ms;
    lv_obj_update_layout(s_dr_conv);
    lv_obj_t *b = lv_obj_get_parent(r->lbl);
    int h = lv_obj_get_height(b);
    if (h != r->h) {
        ESP_LOGI(TAG, "%s bubble %d -> %d px tall at %lld ms (%d chars)", r == &s_rv_you ? "your" : "Puffs'", r->h, h, now_ms(), n);
        r->h = h;
        lv_obj_scroll_to_y(s_dr_conv, LV_COORD_MAX, LV_ANIM_ON);   // a new line: glide up to show it
    }
    return true;
}
static void reveal_start(reveal_t *r, lv_obj_t *lbl)
{
    *r = (reveal_t){ .lbl = lbl };
    lv_label_set_text(lbl, "");
}

static void cv_tick(void)
{
    if (s_view != W_DRAFT || !s_changing || !s_dr_conv) return;
    // listening: your blue bubble appears and breathes until the words come back
    // s_cv_you / s_cv_pal here are the typing rows (deleted when the words arrive)
    if (s_listening && !s_cv_you) s_cv_you = cv_typing(true);   // you're talking
    if (s_cv_part_new && s_cv_you && (s_listening || s_working) && !s_cv_new) {   // your words, growing as you talk
        s_cv_part_new = false;
        if (!live_lbl) {
            lv_obj_delete(s_cv_you);
            live_lbl = cv_bubble(s_cv_part, true);
            s_cv_you = lv_obj_get_parent(lv_obj_get_parent(live_lbl));   // its row
            reveal_start(&s_rv_you, live_lbl);
        }
    }
    // your words: a new one every 160 ms until it catches up with the Mac
    if (live_lbl && s_rv_you.lbl == live_lbl) {
        if (s_rv_you.shown > (int)strlen(s_cv_part)) s_rv_you.shown = 0;   // the rough pass rewrote itself
        reveal_step(&s_rv_you, s_cv_part, strlen(s_cv_part), 160);   // ~30% slower (owner, 9 Dec)
    }
    if (!s_listening && s_cv_you && !s_working && !s_cv_new && !live_lbl) { lv_obj_delete(s_cv_you); s_cv_you = NULL; }   // nothing said
    if (s_working && !s_cv_new && !s_cv_pal) s_cv_pal = cv_typing(false);   // Puffs is thinking
    if (s_cv_new) {
        s_cv_new = false;
        live_lbl = NULL;   // the final words replace the rough ones
        if (s_cv_you) lv_obj_delete(s_cv_you);
        if (*s_cv_heard) cv_bubble(s_cv_heard, true);
        s_rv_you.lbl = NULL;
        s_rv_pal.lbl = NULL;
        s_pal_wait = *s_cv_say != 0;   // Puffs keeps typing until the voice starts
        s_pal_at = now_ms();
        if (s_cv_pal && s_pal_wait) lv_obj_move_to_index(s_cv_pal, -1);   // below your words
        else if (s_cv_pal) { lv_obj_delete(s_cv_pal); s_cv_pal = NULL; }
        s_cv_you = NULL;
    }
    // Puffs' words follow the voice: as far through the text as the clip is
    // through its time; with no voice within 2.5 s, three words a second
    if (s_pal_wait && (s_say_t0 >= s_pal_at || now_ms() - s_pal_at > 2500)) {
        s_pal_wait = false;
        if (s_cv_pal && lv_obj_is_valid(s_cv_pal)) lv_obj_delete(s_cv_pal);
        s_cv_pal = NULL;
        reveal_start(&s_rv_pal, cv_bubble(s_cv_say, false));
    }
    if (s_rv_pal.lbl) {
        int len = strlen(s_cv_say), upto = 0;
        if (s_say_t0 >= s_pal_at && s_say_ms > 0) {
            int64_t el = now_ms() - s_say_t0 + 250;   // a word just ahead of the voice
            upto = el >= s_say_ms ? len : (int)(len * el / s_say_ms);
        } else if (now_ms() - s_pal_at > 2500) {
            upto = len;
        }
        if (upto > 0) reveal_step(&s_rv_pal, s_cv_say, upto < len ? upto : len, s_say_t0 >= s_pal_at ? 60 : 470);   // the voice sets the pace; without it ~2 words a second
        if (s_rv_pal.shown >= len) s_rv_pal.lbl = NULL;
    }
    // the mic: purple while it listens, dim grey otherwise (tap to talk); set only when it flips
    static int was = -1;
    int on = s_listening;
    if (on != was) {
        was = on;
        lv_obj_set_style_bg_color(s_dr_mic, lv_color_hex(on ? COL_PURPLE : 0x2C2834), 0);   // purple and pulsing while it listens (owner prefers this, 9 Dec)
        lv_obj_set_style_image_recolor(s_dr_glyph, lv_color_hex(on ? 0xFFFFFF : 0x78748A), 0);
        lv_obj_set_style_image_recolor_opa(s_dr_glyph, on ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
        hide(s_dr_ring, !on);
    }
}

// The ring: its own steady ~30 fps timer, growing a few px and fading over
// ~1 s (and a little more with your voice). A plain circle border changing
// size and opacity: no transform, so each tick is one small redraw.
static void ring_tick(lv_timer_t *tm)
{
    (void)tm;
    if (!s_dr_ring || lv_obj_has_flag(s_dr_ring, LV_OBJ_FLAG_HIDDEN) || !s_listening) return;
    float ph = (now_ms() % 1000) / 1000.0f;
    float lvl = (audio_level_dbfs() + 60.0f) / 45.0f;
    lvl = lvl < 0 ? 0 : lvl > 1 ? 1 : lvl;
    int d = 96 + 12 + (int)(14 * ph + 8 * lvl) / 2 * 2;   // ~8 px outside the mic, swelling outwards
    lv_obj_set_size(s_dr_ring, d, d);
    lv_obj_set_style_border_opa(s_dr_ring, (lv_opa_t)(153 * (1.0f - ph)), 0);
}

void watch_tick(void)
{
    static int shown_count = -1;
    bsp_display_lock(-1);
    if (!s_badge) build_badge();
    bool fresh = s_d.fresh;
    s_d.fresh = false;
    int n = s_d.count;
    if (n != shown_count) {
        lv_label_set_text_fmt(s_badge_n, "%d", n > 99 ? 99 : n);
        if (s_tile_badge_n) lv_label_set_text_fmt(s_tile_badge_n, "%d", n > 99 ? 99 : n);
        if (shown_count >= 0) ESP_LOGI(TAG, "%d waiting on you", n);
        shown_count = n;
    }
    hide(s_badge, n == 0 || !nav_on_home() || s_view != W_NONE);   // stays while it listens and talks (owner, 9 Dec)
    avatar_badge_beside(!lv_obj_has_flag(s_badge, LV_OBJ_FLAG_HIDDEN), BADGE_X - 27, BADGE_Y);
    hide(s_tile_badge, n == 0);
    if (fresh && s_view == W_LIST) list_fill();
    if (s_dr.fresh) draft_result();
    if (s_flash_until && now_ms() > s_flash_until) { s_flash_until = 0; if (s_view == W_DRAFT) render_body(false); }
    // (the conversation shows Puffs thinking in its own bubble: cv_tick)
    cv_tick();
    swipe_tick();
    if (s_intent) {
        char a = s_intent;
        s_intent = 0;
        ESP_LOGI(TAG, "answer in %s: %c", s_view == W_CARD ? "card" : s_view == W_DRAFT ? "draft" : "-", a);
        if (s_view == W_CARD) {
            if (a == 'y') card_yes_cb(NULL);
            else if (a == 'n') card_no_cb(NULL);
            else if (a == 'e') { show_draft_shell(); s_dr.fresh = false; draft_result(); }   // written with what you said
            else if (a == 'c') { remove_current(); close_all(); }   // handled / later / never: the pal confirms
            else if (a == 'p') {   // a watch to confirm: your words, the plan, Cancel / Watch it
                snprintf(s_cur_id, sizeof(s_cur_id), "%s", s_prop_id);
                card_mode(CM_PROPOSE, s_prop_heard, s_prop_plan);
                s_quiet_next = true;
                post_job(J_ASK, s_prop_id, "");
            } else if (a == '?' && s_cm >= CM_PROPOSE) {   // not understood: it said so; listen once more
                s_quiet_next = true;
                post_job(J_ASK, s_cur_id, "");
            }
        } else if (s_view == W_DRAFT && a == 'c') {
            remove_current();
            close_all();
        }
    }
    if (s_view == W_CARD && !nav_on_home()) close_all();   // an app opened over it
    bsp_display_unlock();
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
    s_q = xQueueCreate(6, sizeof(job_t));
    xTaskCreatePinnedToCoreWithCaps(worker, "watch", 8192, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM);
#endif
}
