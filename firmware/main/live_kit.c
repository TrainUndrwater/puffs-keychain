// live_kit.h: the copy of the Mac's OpenAI key for calls while the Mac is off (21 Dec).
// Plain NVS (the project has no
// encrypted NVS). Everything big is in PSRAM; the key is never in a log line, and is zeroed wherever it was copied.
#include "chores.h"
#include "live_kit.h"
#if CONFIG_PUFFS_LIVE_VOICE
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "cJSON.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "live.h"
#include "live_kit_logic.h"
#include "mac_status.h"
#include "month_count.h"
#include "nav.h"
#include "nvs.h"
#include "sync.h"
#include "talk.h"
#include "use_log.h"

static const char *TAG = "livekit";
#define NS          "livekit"          // NVS: "v", "secret", "session", "most", "place"
#define BODY_MAX    (KIT_SESSION_MAX + KIT_KEY_MAX + 512)
#define HOURLY_MS   (60 * 60 * 1000LL)
#define RETRY_MS    60000              // the Mac didn't answer: again in a minute, once it is answering
#define LOOK_MS     5000

static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static EXT_RAM_BSS_ATTR char s_v[KIT_V_MAX + 1], s_key[KIT_KEY_MAX + 1], s_session[KIT_SESSION_MAX + 1];
static int s_most_s;
static EXT_RAM_BSS_ATTR char s_place[160];   // home for the forecast (wx_place_line), "": the Mac has none
static bool s_have;
static atomic_bool s_save_own;
static atomic_bool s_own;                    // NVS "ownway", kept apart from the kit: a new kit or none leaves it
static atomic_bool s_save_kit, s_erase_kit, s_due;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

void live_kit_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    nvs_handle_t h;
    uint8_t own = 0;
    if (nvs_open("puffs", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "ownway", &own); nvs_close(h); }
    atomic_store(&s_own, own == 1);
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return;   // none kept yet
    size_t nv = sizeof(s_v), nk = sizeof(s_key), ns = sizeof(s_session);
    int32_t most = 0;
    bool ok = nvs_get_str(h, "v", s_v, &nv) == ESP_OK && nvs_get_str(h, "secret", s_key, &nk) == ESP_OK &&
              nvs_get_blob(h, "session", s_session, &ns) == ESP_OK;
    nvs_get_i32(h, "most", &most);
    s_session[KIT_SESSION_MAX] = 0;
    size_t np = sizeof(s_place);
    if (nvs_get_str(h, "place", s_place, &np) != ESP_OK) s_place[0] = 0;   // (a kit from before 22 Dec)
    s_have = ok && kit_fields_ok(s_v, s_key, s_session);
    s_most_s = most;
    if (!s_have) { memset(s_key, 0, sizeof(s_key)); s_v[0] = s_session[0] = 0; }
    nvs_close(h);
    ESP_LOGI(TAG, "%s", s_have ? "a copy is kept" : "none kept");
}

bool live_kit_have(void) { return s_have; }
bool live_own_on(void) { return atomic_load(&s_own); }
void live_own_set(bool on)       // any task; kept by the main loop (live_kit_tick)
{
    if (atomic_exchange(&s_own, on) == on) return;
    atomic_store(&s_save_own, true);
    use_log("live own way: %s", on ? "on" : "off");
}
static void own_save(void)
{
    nvs_handle_t h;
    if (!atomic_load(&s_save_own) || !nav_still()) return;   // (a write to flash stops both cores)
    atomic_store(&s_save_own, false);
    if (nvs_open("puffs", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "ownway", atomic_load(&s_own));
    nvs_commit(h);
    nvs_close(h);
}

bool live_kit_take(char *key, size_t kn, char *session, size_t sn, int *most_ms)
{
    if (!s_lock) return false;
    lock();
    bool ok = s_have && strlen(s_key) < kn && strlen(s_session) < sn;
    if (ok) {
        strlcpy(key, s_key, kn);
        strlcpy(session, s_session, sn);
        *most_ms = kit_most_ms(s_most_s);
    }
    unlock();
    return ok;
}

bool live_kit_key(char *key, size_t kn)
{
    if (!s_lock || !key || !kn) return false;
    lock();
    bool ok = s_have && strlen(s_key) < kn;
    if (ok) strlcpy(key, s_key, kn);
    unlock();
    return ok;
}

bool live_kit_place(wx_place_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!s_lock) return false;
    lock();
    bool ok = wx_place_read(out, s_place);
    unlock();
    return ok;
}

void live_kit_nudge(void)
{
    atomic_store(&s_due, true);
    if (s_task) xTaskNotifyGive(s_task);
}

// ---- the main task: flash is written only here (a task with its stack in PSRAM can't)
void live_kit_tick(void)
{
    own_save();
    if (!s_lock || !(atomic_load(&s_save_kit) || atomic_load(&s_erase_kit))) return;
    if (!atomic_load(&s_erase_kit) && !nav_still()) return;   // a write to flash stops both cores: never while something moves (31 Dec)
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) return;   // next time round: the main loop never waits
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        esp_err_t e = ESP_OK;
        if (atomic_exchange(&s_erase_kit, false)) {
            nvs_erase_key(h, "v");
            nvs_erase_key(h, "secret");
            nvs_erase_key(h, "session");
            nvs_erase_key(h, "most");
            nvs_erase_key(h, "place");
        }
        if (atomic_exchange(&s_save_kit, false) && s_have) {
            e = nvs_set_str(h, "v", s_v);
            if (e == ESP_OK) e = nvs_set_str(h, "secret", s_key);
            if (e == ESP_OK) e = nvs_set_blob(h, "session", s_session, strlen(s_session) + 1);
            if (e == ESP_OK) e = nvs_set_i32(h, "most", s_most_s);
            if (e == ESP_OK) e = nvs_set_str(h, "place", s_place);
        }
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
        if (e != ESP_OK) use_log("live kit: not saved (%s)", esp_err_to_name(e));
    }
    unlock();
}

// ---- the fetch task
static bool open_get(esp_http_client_handle_t c, sync_seal_t **seal, const char *url, int *status)
{
    sync_http_auth(c, HTTP_METHOD_GET, url, false, seal);
    if (!*seal || esp_http_client_open(c, 0) != ESP_OK) return false;   // sealed or nothing: the Mac refuses the plain token
    if (esp_http_client_fetch_headers(c) < 0) return false;
    *status = esp_http_client_get_status_code(c);
    return true;
}

static int read_body(esp_http_client_handle_t c, sync_seal_t *seal, char *buf, int most)
{
    int n = 0, k;
    while (n < most && (k = sync_http_read(c, seal, buf + n, most - n)) > 0) n += k;
    buf[n] = 0;
    return sync_http_complete(seal) ? n : -1;   // forged or cut short: as if nothing came
}

static void fetch(char *body)
{
    char url[192], have[KIT_V_MAX + 1];
    lock();
    strlcpy(have, s_have ? s_v : "", sizeof(have));
    unlock();
    snprintf(url, sizeof(url), "%s/live/kit?have=%s", sync_bridge_url(), have);
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = 5000, .buffer_size = 2048 };
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return;
    sync_seal_t *seal = NULL;
    int status = 0;
    bool reached = open_get(c, &seal, url, &status), good = false;
    if (reached && (status == 200 || status == 410) && read_body(c, seal, body, BODY_MAX) < 0) reached = false;
    cJSON *j = NULL;
    if (reached && status == 200 && (j = cJSON_Parse(body))) {
        cJSON *k = cJSON_GetObjectItem(j, "key");
        const char *v = cJSON_GetStringValue(cJSON_GetObjectItem(j, "v")), *key = cJSON_GetStringValue(k);
        cJSON *sess = cJSON_GetObjectItem(j, "session");
        char *s = cJSON_IsObject(sess) ? cJSON_PrintUnformatted(sess) : NULL;
        int most = (int)cJSON_GetNumberValue(cJSON_GetObjectItem(j, "most_seconds"));
        good = kit_fields_ok(v, key, s);
        cJSON *pl = cJSON_GetObjectItem(j, "place");
        wx_place_t home;
        wx_place_set(&home, cJSON_GetStringValue(cJSON_GetObjectItem(pl, "city")), cJSON_GetNumberValue(cJSON_GetObjectItem(pl, "lat")),
                     cJSON_GetNumberValue(cJSON_GetObjectItem(pl, "lon")), cJSON_GetStringValue(cJSON_GetObjectItem(pl, "timezone")));
        if (good) {
            lock();
            wx_place_line(s_place, sizeof(s_place), &home);   // "" when it isn't one
            strlcpy(s_v, v, sizeof(s_v));
            strlcpy(s_key, key, sizeof(s_key));
            strlcpy(s_session, s, sizeof(s_session));
            s_most_s = most > 0 ? most : KIT_MOST_S;
            s_have = true;
            unlock();
        }
        if (key) memset((char *)key, 0, strlen(key));   // cJSON's copy: gone before it is freed
        free(s);
        cJSON_Delete(j);
    }
    memset(body, 0, BODY_MAX + 1);
    kit_act_t a = kit_reply(status, reached, good);
    lock();
    bool home = s_place[0] != 0;
    unlock();
    // one line a fetch, never the key: did the Mac answer, and does Puffs know home for the forecast (22 Dec)
    use_log("live kit: asked, %s %d, home %s", reached ? "answer" : "no answer", status, home ? "known" : "not known");
    if (a == KIT_STORE) {
        atomic_store(&s_save_kit, true);
        use_log("live kit: a new copy from the Mac, for calls while it is off");
    } else if (a == KIT_ERASE) {
        lock();
        bool had = s_have;
        s_have = false;
        memset(s_key, 0, sizeof(s_key));
        s_v[0] = s_session[0] = s_place[0] = 0;
        unlock();
        atomic_store(&s_erase_kit, true);
        if (had) use_log("live kit: erased (the Mac has no OpenAI key now)");
    }
    esp_http_client_cleanup(c);
    sync_http_done(&seal);
    if (!reached) atomic_store(&s_due, true);    // kept as it was; tried again
}

static void kit_task(void *arg)
{
    int64_t next = 0, tried = -RETRY_MS;
    atomic_store(&s_due, true);        // at boot, as soon as the Mac answers
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(LOOK_MS));
        month_tick();
        int64_t t = now_ms();
        if (t >= next) atomic_store(&s_due, true);
        // from home only, with the Mac answering, and never in the middle of a call or a question
        if (!atomic_load(&s_due) || !sync_connected() || sync_away() || !mac_online() || live_busy() || talk_busy())
            continue;
        if (t - tried < RETRY_MS && t < next) continue;   // (once a minute at most)
        if (!chore_begin()) continue;
        tried = t;
        atomic_store(&s_due, false);
        // its ~9 KB body only for the fetch (27 Dec memory batch: held all day for an hourly ask); none: in a minute
        char *body = heap_caps_malloc(BODY_MAX + 1, MALLOC_CAP_SPIRAM);
        if (!body) { atomic_store(&s_due, true); chore_end(); continue; }
        fetch(body);
        chore_end();
        heap_caps_free(body);   // (fetch zeroes it)
        if (!atomic_load(&s_due)) next = t + HOURLY_MS;
    }
}

void live_kit_start(void)
{
    if (!s_lock) return;
    if (xTaskCreatePinnedToCoreWithCaps(kit_task, "livekit", 6144, NULL, 2, &s_task, 0, MALLOC_CAP_SPIRAM) != pdPASS)
        ESP_LOGW(TAG, "no fetch task: the copy isn't refreshed this boot");
}
#endif
