// house_notes.h. All of it in PSRAM; the request and the file are the short task's (draw.c's pattern). The notes and
// what was said are never in a log line, only how many changed.
#include "house_notes.h"
#if CONFIG_PUFFS_LIVE_VOICE
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cJSON.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "live.h"
#include "live_kit.h"
#include "live_kit_logic.h"
#include "mac_status.h"
#include "storage.h"
#include "sync.h"
#include "use_log.h"
#include "watch.h"

#define FILE_PATH   STORAGE_ROOT "/puffs/camera_notes.txt"
#define RESPONSES   "https://api.openai.com/v1/responses"
#define ANSWER_MAX  (24 * 1024)
#define SYNC_AGAIN_MS (10 * 60 * 1000)   // the Mac didn't take it (off, or from before 22 Dec)

static SemaphoreHandle_t s_mu;           // s_h and s_pend
static EXT_RAM_BSS_ATTR house_t s_h;
static EXT_RAM_BSS_ATTR house_said_t s_said;   // the call going on (its words, live.c's lock)
static bool s_about;                     // that call is about a camera video
#define CLIP_FRESH_MS 10000              // the call starts right after the tap: one that didn't leaves nothing for the next
static EXT_RAM_BSS_ATTR char s_clip[200], s_clip_next[200];   // what that video showed; the same for a call about to start
static int64_t s_clip_at;
static char *s_pend;                     // a finished call's words, waiting for the task
static int s_tries;
static int64_t s_ask_at, s_sync_at;
static bool s_loaded, s_first;           // the file was looked for; there was none
static atomic_bool s_save, s_sync, s_task_on;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void lock(void) { xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }

void house_notes_init(void) { s_mu = xSemaphoreCreateMutex(); }

// ---- the call
void house_notes_clip(const char *where, const char *line)
{
    snprintf(s_clip_next, sizeof(s_clip_next), "%s%s%s", where ? where : "", where && *where ? ": " : "", line ? line : "");
    s_clip_at = now_ms();
}
void house_notes_call_begin(const char *about)
{
    house_said_start(&s_said);
    s_about = about && *about;
    strlcpy(s_clip, s_about && now_ms() - s_clip_at < CLIP_FRESH_MS ? s_clip_next : "", sizeof(s_clip));
    s_clip_next[0] = 0;
}
void house_notes_heard(bool them, const char *words) { house_said_add(&s_said, them, words); }

void house_notes_call_end(void)
{
    if (!s_mu || !house_worth_asking(&s_said, s_about)) return;   // most calls: no request at all
    size_t n = s_said.n + sizeof(s_clip) + 48;
    char *c = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (!c) return;
    snprintf(c, n, "%s%s%s%s", *s_clip ? "(They had just watched a clip. " : "", s_clip, *s_clip ? ")\n" : "", s_said.t);
    lock();
    heap_caps_free(s_pend);
    s_pend = c;
    s_tries = 0;
    s_ask_at = 0;
    unlock();
}

char *house_notes_for_call(void)
{
    if (!s_mu) return NULL;
    char *out = heap_caps_malloc(HOUSE_FILE_MAX + 600, MALLOC_CAP_SPIRAM);
    lock();
    bool any = out && house_for_call(&s_h, out, HOUSE_FILE_MAX + 256);
    unlock();
    if (out && *s_clip) {   // (the Mac tells its own calls)
        size_t k = any ? strlen(out) : 0;
        snprintf(out + k, HOUSE_FILE_MAX + 600 - k, "%sThey just watched a camera clip and are talking about it. What it showed: %s.", any ? " " : "", s_clip);
        any = true;
    }
    if (!any) { heap_caps_free(out); return NULL; }
    return out;
}

int house_notes_copy(house_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!s_mu) return 0;
    lock();
    *out = s_h;
    unlock();
    return out->n;
}

void house_notes_delete(const char *line)
{
    if (!s_mu) return;
    lock();
    bool did = false;
    for (int i = 0; i < s_h.n && !did; i++) if (!strcmp(s_h.t[i], line)) did = house_remove(&s_h, i);
    unlock();
    if (did) { atomic_store(&s_save, true); atomic_store(&s_sync, true); s_sync_at = 0; }
}

// ---- the task: the file, the request, the Mac
static void save(void)
{
    if (!storage_ready()) return;        // no SD card: kept till the restart, and the Mac has them
    char *b = heap_caps_malloc(HOUSE_FILE_MAX, MALLOC_CAP_SPIRAM);
    if (!b) return;
    lock();
    size_t n = house_write(&s_h, b, HOUSE_FILE_MAX);
    unlock();
    mkdir(STORAGE_ROOT "/puffs", 0775);
    FILE *f = fopen(FILE_PATH ".part", "w");
    bool ok = f && fwrite(b, 1, n, f) == n;
    if (f && fclose(f) != 0) ok = false;
    if (ok) { unlink(FILE_PATH); ok = rename(FILE_PATH ".part", FILE_PATH) == 0; }   // whole or not at all
    if (!ok) use_log("camera notes: not saved to the SD card");
    heap_caps_free(b);
}

static char *request_body(const char *said, const house_t *sent)
{
    char *in = heap_caps_malloc(HOUSE_FILE_MAX + 5 * HOUSE_LINES + HOUSE_SAID_MAX + 400, MALLOC_CAP_SPIRAM);
    cJSON *b = cJSON_CreateObject(), *schema = cJSON_Parse(HOUSE_SCHEMA);
    char *out = NULL;
    if (in && b && schema) {
        int k = sprintf(in, "The list:\n");
        for (int i = 0; i < sent->n; i++) k += sprintf(in + k, "%d. %s\n", i + 1, sent->t[i]);
        if (!sent->n) k += sprintf(in + k, "(empty)\n");
        sprintf(in + k, "\nThe call:\n%s", said);
        cJSON_AddStringToObject(b, "model", HOUSE_MODEL);
        cJSON_AddStringToObject(b, "instructions", HOUSE_ASK);
        cJSON_AddStringToObject(b, "input", in);
        cJSON_AddBoolToObject(b, "store", false);
        cJSON_AddStringToObject(cJSON_AddObjectToObject(b, "reasoning"), "effort", "none");
        cJSON_AddNumberToObject(b, "max_output_tokens", 500);
        cJSON *f = cJSON_AddObjectToObject(cJSON_AddObjectToObject(b, "text"), "format");
        cJSON_AddStringToObject(f, "type", "json_schema");
        cJSON_AddStringToObject(f, "name", "changes");
        cJSON_AddItemToObject(f, "schema", schema);
        schema = NULL;
        cJSON_AddBoolToObject(f, "strict", true);
        out = cJSON_PrintUnformatted(b);
    }
    cJSON_Delete(schema);
    cJSON_Delete(b);
    heap_caps_free(in);
    return out;
}

static int changes(const char *answer, const house_t *sent)   // OpenAI's answer into the list: how many, -1: no answer in it
{
    cJSON *r = cJSON_Parse(answer), *o, *p, *got = NULL;
    cJSON_ArrayForEach(o, cJSON_GetObjectItem(r, "output"))
        cJSON_ArrayForEach(p, cJSON_GetObjectItem(o, "content"))
            if (!got && cJSON_IsString(cJSON_GetObjectItem(p, "text"))) got = cJSON_Parse(cJSON_GetObjectItem(p, "text")->valuestring);
    cJSON *list = cJSON_GetObjectItem(got, "changes"), *c;
    int did = -1;
    if (cJSON_IsArray(list)) {
        house_op_t ops[HOUSE_OPS];
        int n = 0;
        cJSON_ArrayForEach(c, list) {
            const char *what = cJSON_GetStringValue(cJSON_GetObjectItem(c, "do")), *line = cJSON_GetStringValue(cJSON_GetObjectItem(c, "line"));
            cJSON *k = cJSON_GetObjectItem(c, "n");
            if (what && n < HOUSE_OPS) ops[n++] = (house_op_t){ what[0], cJSON_IsNumber(k) ? k->valueint : 0, line ? line : "" };
        }
        lock();
        did = memcmp(&s_h, sent, sizeof(s_h)) ? -1 : house_apply(&s_h, ops, n);   // a line deleted meanwhile: asked again
        unlock();
    }
    cJSON_Delete(got);
    cJSON_Delete(r);
    return did;
}

static void ask(void)   // what the call said about the cameras, once
{
    lock();
    char *said = s_pend;
    s_pend = NULL;
    int tries = ++s_tries;
    unlock();
    if (!said) return;
    int64_t t0 = now_ms();
    int status = 0, did = -1;
    char *secret = heap_caps_calloc(1, KIT_KEY_MAX + 1, MALLOC_CAP_SPIRAM), *got = heap_caps_malloc(ANSWER_MAX + 1, MALLOC_CAP_SPIRAM), *body = NULL;   // puffs-allow-secret: a buffer, filled from the kit at run time
    house_t *sent = heap_caps_malloc(sizeof(house_t), MALLOC_CAP_SPIRAM);
    if (sent) { house_notes_copy(sent); body = request_body(said, sent); }
    bool have = secret && live_kit_key(secret, KIT_KEY_MAX + 1);
    if (have && got && body) {
        esp_http_client_handle_t c = live_openai_post(RESPONSES, secret, 20000);
        int n = strlen(body), out = 0, in = 0, k;
        if (c && esp_http_client_open(c, n) == ESP_OK) {
            while (out < n && (k = esp_http_client_write(c, body + out, n - out)) > 0) out += k;
            if (out == n && esp_http_client_fetch_headers(c) >= 0) status = esp_http_client_get_status_code(c);
            while (status == 200 && in < ANSWER_MAX && (k = esp_http_client_read(c, got + in, ANSWER_MAX - in)) > 0) in += k;
            got[in] = 0;
        }
        if (c) esp_http_client_cleanup(c);
        if (status == 200) did = changes(got, sent);
    }
    if (secret) memset(secret, 0, KIT_KEY_MAX + 1);
    heap_caps_free(secret);
    use_log("camera notes: asked after the call, %d, %d changed, in %d ms", status, did, (int)(now_ms() - t0));
    if (did > 0) { atomic_store(&s_save, true); atomic_store(&s_sync, true); s_sync_at = 0; }
    lock();
    if (did < 0 && have && tries < 3 && (!status || status == 200 || status == 429 || status >= 500) && !s_pend) {   // again in a minute, three times in all
        s_pend = said;
        said = NULL;
        s_ask_at = now_ms() + 60000;
    }
    unlock();
    heap_caps_free(said);
    heap_caps_free(sent);
    heap_caps_free(got);
    cJSON_free(body);
}

// POST /household {"lines": [...], "new": Puffs had no list}: the Mac keeps a copy. The first time ever, or for a new
// list, it answers with "lines" of its own (what it was told before, or kept from here): those are taken in
static void sync_mac(void)
{
    cJSON *b = cJSON_CreateObject(), *lines = cJSON_AddArrayToObject(b, "lines");
    bool first = s_first;
    lock();
    for (int i = 0; i < s_h.n; i++) cJSON_AddItemToArray(lines, cJSON_CreateString(s_h.t[i]));
    unlock();
    cJSON_AddBoolToObject(b, "new", first);
    char *body = cJSON_PrintUnformatted(b), *got = heap_caps_malloc(2 * HOUSE_FILE_MAX, MALLOC_CAP_SPIRAM);
    cJSON_Delete(b);
    atomic_store(&s_sync, false);        // (a change while it goes sets it again)
    if (body && got && watch_post("/household", body, got, 2 * HOUSE_FILE_MAX, 5000) > 0) {
        cJSON *r = cJSON_Parse(got), *l;
        bool added = false;
        lock();
        cJSON_ArrayForEach(l, cJSON_GetObjectItem(r, "lines")) added = house_add(&s_h, cJSON_GetStringValue(l)) || added;
        unlock();
        cJSON_Delete(r);
        if (first || added) atomic_store(&s_save, true);   // even when empty: from now on Puffs' list is the one
        s_first = false;
    } else {
        atomic_store(&s_sync, true);
        s_sync_at = now_ms() + SYNC_AGAIN_MS;
    }
    cJSON_free(body);
    heap_caps_free(got);
}

static bool ask_due(void) { return s_pend && now_ms() >= s_ask_at && sync_connected(); }
static bool sync_due(void) { return atomic_load(&s_sync) && now_ms() >= s_sync_at && sync_connected() && !sync_away() && mac_online() && !live_busy(); }

static void notes_task(void *arg)
{
    (void)arg;
    if (ask_due()) ask();
    if (atomic_exchange(&s_save, false)) save();
    if (sync_due()) sync_mac();
    if (atomic_exchange(&s_save, false)) save();
    atomic_store(&s_task_on, false);
    vTaskDeleteWithCaps(NULL);
}

void house_notes_tick(void)
{
    if (!s_mu || atomic_load(&s_task_on)) return;
    if (!s_loaded) {
        if (!storage_ready() && now_ms() < 30000) return;   // no SD card half a minute in: without one
        s_loaded = true;
        char *b = heap_caps_calloc(1, HOUSE_FILE_MAX + 1, MALLOC_CAP_SPIRAM);
        FILE *f = b && storage_ready() ? fopen(FILE_PATH, "r") : NULL;
        s_first = !f;
        if (f) {
            b[fread(b, 1, HOUSE_FILE_MAX, f)] = 0;
            fclose(f);
            lock();
            house_read(&s_h, b);
            unlock();
        }
        heap_caps_free(b);
        atomic_store(&s_sync, true);     // once a boot, and after each change
    }
    if (!ask_due() && !atomic_load(&s_save) && !sync_due()) return;
    atomic_store(&s_task_on, true);
    if (xTaskCreateWithCaps(notes_task, "housenotes", 8192, NULL, 2, NULL, MALLOC_CAP_SPIRAM) != pdPASS) atomic_store(&s_task_on, false);
}
#endif
