// sonos_find.h. Everything big is in PSRAM; nothing goes through cJSON (sonos_find_logic.h).
#include "sonos_find.h"
#if CONFIG_PUFFS_LIVE_VOICE
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_crt_bundle.h"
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
#include "nvs.h"
#include "sonos_direct.h"
#include "sonos_find_logic.h"
#include "sync.h"
#include "talk.h"
#include "use_log.h"

#define NS          "sonosfind"              // NVS: "on", "keep"
#define RESPONSES   "https://api.openai.com/v1/responses"
#define ANSWER_MAX  (112 * 1024)             // Sonos' tools, packed: about 45 KB for its 34
#define PS_SPARE    (64 * 1024)              // left for the call itself
#define BODY_MAX    (SF_ACCESS_MAX + 2560)
#define KIT_ANSWER  (SF_KEEP_MAX + 256)
#define SAVE_WAIT_MS 3000
#define SAVE_AGAIN_MS 5000                   // flash didn't take it: tried again until it does
#define ASK_MS      60000                    // the Mac asked for a sign-in: once a minute at first,
#define ASK_SLOW_MS (30 * 60 * 1000)         // then every half hour
#define ASK_QUICK   15

static SemaphoreHandle_t s_mu, s_saved;      // s_keep and the pass; a save is done
static EXT_RAM_BSS_ATTR sf_keep_t s_keep;
static EXT_RAM_BSS_ATTR char s_access[SF_ACCESS_MAX + 1], s_line[SF_KEEP_MAX];
static int64_t s_access_until, s_ask_at;
static int s_asked;
static atomic_bool s_on, s_have, s_ended, s_told, s_save, s_again, s_task_on;   // s_told: the Mac knows Puffs has it
static atomic_bool s_flash;                  // s_keep's id is in flash: only then is it named to the Mac, which deletes its copy

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void *ps(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

void sonos_find_init(void)
{
    s_mu = xSemaphoreCreateMutex();
    s_saved = xSemaphoreCreateBinary();
    nvs_handle_t h;
    if (!s_mu || !s_saved || nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return;
    uint8_t on = 0, told = 0;
    size_t n = sizeof(s_line);
    nvs_get_u8(h, "on", &on);
    nvs_get_u8(h, "told", &told);
    if (nvs_get_str(h, "keep", s_line, &n) == ESP_OK) atomic_store(&s_have, sf_keep_read(&s_keep, s_line));
    memset(s_line, 0, sizeof(s_line));
    nvs_close(h);
    atomic_store(&s_flash, atomic_load(&s_have));
    atomic_store(&s_on, on == 1);
    atomic_store(&s_told, told == 1);
}

bool sonos_find_on(void) { return atomic_load(&s_on); }
void sonos_find_set(bool on)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "on", on);
        nvs_commit(h);
        nvs_close(h);
    }
    atomic_store(&s_on, on);
    s_asked = 0;
    s_ask_at = 0;
    use_log("sonos find: switched %s, sign-in %s", on ? "on" : "off", atomic_load(&s_have) ? "kept" : "none");
}
const char *sonos_find_line(void)
{
    return atomic_load(&s_ended) ? "Sign in on the Mac again" : atomic_load(&s_have) ? "Ask for it by name in a call" : "Sign in on the Mac once";
}

// ---- the sign-in saved: flash is written only by the main task (a task with its stack in PSRAM can't)
static void save_tick(void)
{
    static int64_t again_at;
    if (!atomic_load(&s_save) || (atomic_load(&s_again) && now_ms() < again_at) || xSemaphoreTake(s_mu, 0) != pdTRUE) return;
    atomic_store(&s_save, false);
    nvs_handle_t h;
    esp_err_t e = ESP_FAIL;
    if (sf_keep_line(s_line, sizeof(s_line), &s_keep) && (e = nvs_open(NS, NVS_READWRITE, &h)) == ESP_OK) {
        e = nvs_set_str(h, "keep", s_line);      // one item: NVS keeps the old one until the new one is whole
        if (e == ESP_OK) e = nvs_set_u8(h, "told", atomic_load(&s_told));
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
    }
    memset(s_line, 0, sizeof(s_line));
    xSemaphoreGive(s_mu);
    if (e == ESP_OK) { atomic_store(&s_again, false); atomic_store(&s_flash, true); xSemaphoreGive(s_saved); return; }
    again_at = now_ms() + SAVE_AGAIN_MS;
    if (!atomic_exchange(&s_again, true)) use_log("sonos find: the sign-in wasn't saved (%s)", esp_err_to_name(e));
    atomic_store(&s_save, true);
}
static bool save_and_wait(void)
{
    xSemaphoreTake(s_saved, 0);
    atomic_store(&s_again, false);
    atomic_store(&s_save, true);
    return xSemaphoreTake(s_saved, pdMS_TO_TICKS(SAVE_WAIT_MS)) == pdTRUE;
}

// ---- from the Mac, once: GET /sonos/kit?have=<id>, sealed. 200: a sign-in; 204: none, or the one Puffs has (the Mac
// then deletes its copy: only one place may use a refresh token that changes each time)
static void kit_ask(void)
{
    char url[192], have[SF_ID_MAX + 1];
    xSemaphoreTake(s_mu, portMAX_DELAY);
    strlcpy(have, atomic_load(&s_flash) ? s_keep.id : "", sizeof(have));
    xSemaphoreGive(s_mu);
    snprintf(url, sizeof(url), "%s/sonos/kit?have=%s", sync_bridge_url(), have);
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = 5000, .buffer_size = 2048 };
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    char *b = ps(KIT_ANSWER + 1);
    sf_keep_t *got = ps(sizeof(*got));
    sync_seal_t *seal = NULL;
    int status = 0, n = 0, k;
    bool whole = false, took = false;
    if (c && b && got) {
        sync_http_auth(c, HTTP_METHOD_GET, url, false, &seal);
        if (seal && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0) {
            status = esp_http_client_get_status_code(c);
            if (status == 200) {
                while (n < KIT_ANSWER && (k = sync_http_read(c, seal, b + n, KIT_ANSWER - n)) > 0) n += k;
                whole = sync_http_complete(seal);
            }
        }
        b[n] = 0;
        if (whole && sf_keep_json(got, b, n) && strcmp(got->id, have)) {
            xSemaphoreTake(s_mu, portMAX_DELAY);
            atomic_store(&s_flash, false);
            s_keep = *got;
            s_access[0] = 0;
            xSemaphoreGive(s_mu);
            atomic_store(&s_told, false);
            atomic_store(&s_have, true);
            atomic_store(&s_ended, false);
            took = save_and_wait();              // the Mac is told only once it is in flash
            s_ask_at = took ? 0 : now_ms() + ASK_MS;
            s_asked = 0;
        } else if (status == 204 && *have && !atomic_load(&s_told)) {
            atomic_store(&s_told, true);
            atomic_store(&s_save, true);
        }
    }
    if (took || status == 200) use_log("sonos find: a sign-in from the Mac, %s", took ? "kept" : "not kept");
    if (b) memset(b, 0, KIT_ANSWER + 1);
    if (got) memset(got, 0, sizeof(*got));
    heap_caps_free(b);
    heap_caps_free(got);
    if (c) esp_http_client_cleanup(c);
    sync_http_done(&seal);
}
static void kit_task(void *arg)
{
    (void)arg;
    kit_ask();
    atomic_store(&s_task_on, false);
    vTaskDeleteWithCaps(NULL);
}

void sonos_find_tick(void)
{
    if (!s_mu) return;
    save_tick();
    bool want = !atomic_load(&s_have) || atomic_load(&s_ended) || !atomic_load(&s_told);
    if (!atomic_load(&s_on) || !want || now_ms() < s_ask_at || atomic_load(&s_task_on)) return;
    if (!sync_connected() || sync_away() || !mac_online() || live_busy() || talk_busy()) return;
    s_ask_at = now_ms() + (++s_asked > ASK_QUICK ? ASK_SLOW_MS : ASK_MS);
    atomic_store(&s_task_on, true);
    if (xTaskCreateWithCaps(kit_task, "sonoskit", 6144, NULL, 2, NULL, MALLOC_CAP_SPIRAM) != pdPASS) atomic_store(&s_task_on, false);
}

// ---- HTTPS, one deadline for the whole of it
// Sends the parts one after another; the answer into got, packed. Its status; 0: no whole answer. *sent: all of it went out
static int post(esp_http_client_handle_t c, const char *const *part, const int *len, int parts, char *got, int cap, int64_t end, bool *sent, int *n)
{
    int total = 0, status = 0, k = 0;
    js_pack_t pack = { 0 };
    *n = 0;
    *sent = false;
    for (int i = 0; i < parts; i++) total += len[i];
    int left = (int)(end - now_ms());
    if (left < 500) return 0;
    esp_http_client_set_timeout_ms(c, left);
    if (esp_http_client_open(c, total) != ESP_OK) return 0;
    for (int i = 0; i < parts; i++)
        for (int o = 0; o < len[i]; o += k)
            if ((k = esp_http_client_write(c, part[i] + o, len[i] - o)) <= 0 || now_ms() > end) return 0;
    *sent = true;
    if ((left = (int)(end - now_ms())) < 100) return 0;
    esp_http_client_set_timeout_ms(c, left);
    if (esp_http_client_fetch_headers(c) < 0) return 0;
    status = esp_http_client_get_status_code(c);
    while (*n < cap && (left = (int)(end - now_ms())) > 0) {
        esp_http_client_set_timeout_ms(c, left);   // each piece only the time that is left
        if ((k = esp_http_client_read(c, got + *n, cap - *n)) <= 0) break;
        *n += (int)js_pack(&pack, got + *n, k);
    }
    return esp_http_client_is_complete_data_received(c) ? status : 0;
}

// An access pass that is still good, or a new one. A new refresh token is in flash before the pass is used
static find_t pass(char *got, int cap, int64_t end)
{
    if (s_access[0] && now_ms() < s_access_until) return FIND_STARTED;
    esp_http_client_config_t cfg = { .url = SF_TOKEN_URL, .method = HTTP_METHOD_POST, .timeout_ms = 6000, .buffer_size = 2048,
                                     .buffer_size_tx = 1024, .crt_bundle_attach = esp_crt_bundle_attach, .disable_auto_redirect = true };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    const size_t fn = 3 * SF_KEEP_MAX + 256;
    char *form = ps(fn);
    int status = 0, n = 0, secs = 0;
    bool sent = false, turned = false, ok = false, saved = true;
    int64_t t0 = now_ms(), by = t0 + 6000 < end ? t0 + 6000 : end;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool ready = c && form && sf_refresh_form(form, fn, &s_keep);
    xSemaphoreGive(s_mu);
    if (ready) {
        esp_http_client_set_header(c, "Content-Type", "application/x-www-form-urlencoded");
        int fl = (int)strlen(form);
        status = post(c, (const char *const[]){ form }, &fl, 1, got, cap, by, &sent, &n);
    }
    if (status == 200) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        ok = sf_token(got, n, &s_keep, s_access, sizeof(s_access), &secs, &turned);
        xSemaphoreGive(s_mu);
        s_access_until = now_ms() + (int64_t)(secs > 240 ? secs - 120 : secs / 2) * 1000;
        if (turned) saved = save_and_wait();     // (not in time: the next tick still saves it, and says so if it can't)
    }
    if (form) memset(form, 0, fn);
    heap_caps_free(form);
    memset(got, 0, n);
    if (c) esp_http_client_cleanup(c);
    if (status == 400 || status == 401) { atomic_store(&s_ended, true); atomic_store(&s_told, false); s_ask_at = 0; s_asked = 0; }
    use_log("sonos find: a pass, %d in %d ms, good for %d s, refresh %s%s", status, (int)(now_ms() - t0), secs, turned ? "new" : "the same",
            saved ? "" : ", NOT SAVED YET");
    return ok ? FIND_STARTED : status == 400 || status == 401 ? FIND_SIGNIN_ENDED : FIND_FAILED;
}

find_t sonos_find(const char *query, const char *group, int wait_ms)
{
    int64_t t0 = now_ms(), end = t0 + wait_ms;
    if (!s_mu || !atomic_load(&s_have)) return FIND_NO_SIGNIN;
    if (atomic_load(&s_ended)) return FIND_SIGNIN_ENDED;
    // room first: a call going on needs its own
    if (!sd_heap_ok() || heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < ANSWER_MAX + 2 * BODY_MAX + PS_SPARE) {
        use_log("sonos find: no memory for it (internal %u, PSRAM %u KB)", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
        return FIND_FAILED;
    }
    char *got = ps(ANSWER_MAX + 1), *body = ps(BODY_MAX), *key = heap_caps_calloc(1, KIT_KEY_MAX + 1, MALLOC_CAP_SPIRAM);   // puffs-allow-secret: a buffer, filled from the kit at run time
    char tail[SF_APPROVAL_MAX + 160], approval[SF_APPROVAL_MAX] = "";
    esp_http_client_handle_t c = NULL;
    find_t r = FIND_FAILED;
    sf_vet_t v = SF_BAD;
    sf_ran_t ran = SF_UNSURE;
    js_t out = { NULL, NULL };
    int st1 = 0, st2 = 0, n = 0, listed = 0, ms1 = 0;
    bool sent = false, went = false;
    if (!got || !body || !key || !live_kit_key(key, KIT_KEY_MAX + 1)) goto done;
    if ((r = pass(got, ANSWER_MAX, end)) != FIND_STARTED) goto done;
    r = FIND_FAILED;
    if (!sf_ask_body(body, BODY_MAX, query, group, s_access) || !(c = live_openai_post(RESPONSES, key, 10000))) goto done;
    int64_t t1 = now_ms();
    int len = (int)strlen(body);
    st1 = post(c, (const char *const[]){ body }, &len, 1, got, ANSWER_MAX, end, &sent, &n);
    ms1 = (int)(now_ms() - t1);
    listed = n;
    if (st1 != 200) goto done;
    v = sf_vet(got, n, group, approval, sizeof(approval), &out);
    if (v == SF_NO_TOOLS) s_access[0] = 0;   // maybe the pass: a new one next time
    if (v != SF_OK) { r = v == SF_NO_PICK || v == SF_REFUSED ? FIND_NOT_FOUND : FIND_FAILED; goto done; }
    if (end - now_ms() < 3000) goto done;    // too late to hear how it went: nothing started
    if (!sf_go_body(body, BODY_MAX, tail, sizeof(tail), query, group, s_access, approval)) goto done;
    // the same connection when it is still open; the first answer's output is sent from where it lies, then written over
    st2 = post(c, (const char *const[]){ body, out.p + 1, tail }, (const int[]){ (int)strlen(body), (int)(out.e - out.p - 2), (int)strlen(tail) },
               3, got, ANSWER_MAX, end, &went, &n);
    if (st2 == 200) ran = sf_ran(got, n, approval);
    r = !went || (st2 >= 400 && st2 < 500) ? FIND_FAILED : ran == SF_RAN ? FIND_STARTED : ran == SF_FAILED ? FIND_NOT_FOUND : FIND_UNSURE;
done:
    if (c) esp_http_client_cleanup(c);
    if (key) memset(key, 0, KIT_KEY_MAX + 1);
    if (body) memset(body, 0, BODY_MAX);
    heap_caps_free(key);
    heap_caps_free(body);
    heap_caps_free(got);
    use_log("sonos find: %d; asked %d in %d ms (%d B), check %d, started %d (%d); %d ms", r, st1, ms1, listed, v, st2, ran, (int)(now_ms() - t0));
    return r;
}
#endif
