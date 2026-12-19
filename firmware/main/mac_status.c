// mac_status.c: What the Mac is up to (milestone 5+).
// (the header, mac_status.h, describes how it is used)
#include "mac_status.h"
#include "storage.h"
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "freertos/semphr.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "cJSON.h"
#include "app.h"
#include "sync.h"
#include "talk.h"

static SemaphoreHandle_t s_lock;
static bool s_working;
static volatile bool s_online;
static int s_count;
static char s_task[48];
static char s_wkind[12];
static char s_wtext[48];
static char s_sugg[160];
static char s_done[48];
static int s_done_seq = -1;   // -1: not seen yet, so old news isn't announced at boot

#define POLL_MS     5000    // while you're using it, or the Mac is working on something
#define POLL_IDLE_MS 20000  // nobody around: a quarter of the Wi-Fi wake-ups (efficiency, 10 Dec)
#define ACTIVE_MS   120000
#define BODY_MAX    2048

static void copy_str(char *dst, size_t n, const cJSON *item)
{
    const char *v = cJSON_IsString(item) ? item->valuestring : "";
    snprintf(dst, n, "%s", v);
}

static void apply(const char *body)
{
    cJSON *root = cJSON_Parse(body);
    if (!root) return;
    const cJSON *tasks = cJSON_GetObjectItem(root, "tasks");
    int count = cJSON_IsArray(tasks) ? cJSON_GetArraySize(tasks) : 0;
    const cJSON *first = count ? cJSON_GetArrayItem(tasks, 0) : NULL;
    const cJSON *weather = cJSON_GetObjectItem(root, "weather");

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool was = s_working;
    s_count = count;
    s_working = count > 0;
    copy_str(s_task, sizeof(s_task), first ? cJSON_GetObjectItem(first, "name") : NULL);
    copy_str(s_wkind, sizeof(s_wkind), cJSON_IsObject(weather) ? cJSON_GetObjectItem(weather, "kind") : NULL);
    copy_str(s_wtext, sizeof(s_wtext), cJSON_IsObject(weather) ? cJSON_GetObjectItem(weather, "text") : NULL);
    copy_str(s_sugg, sizeof(s_sugg), cJSON_GetObjectItem(root, "suggestion"));
    const cJSON *done = cJSON_GetObjectItem(root, "done");
    const cJSON *seq = cJSON_IsObject(done) ? cJSON_GetObjectItem(done, "seq") : NULL;
    bool announce = false;
    if (cJSON_IsNumber(seq) && seq->valueint != s_done_seq) {
        announce = s_done_seq >= 0;
        s_done_seq = seq->valueint;
        copy_str(s_done, sizeof(s_done), cJSON_GetObjectItem(done, "show"));
    } else if (!cJSON_IsObject(done) && s_done_seq < 0) {
        s_done_seq = 0;
    }
    bool now = s_working;
    xSemaphoreGive(s_lock);
    cJSON_Delete(root);

    if (now != was) app_post(EV_MAC_WORKING, now);
    if (announce) app_post(EV_MAC_DONE, 0);
}

static void forget(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool was = s_working;
    s_working = false;
    s_count = 0;
    s_task[0] = 0;
    xSemaphoreGive(s_lock);
    if (was) app_post(EV_MAC_WORKING, 0);
}

static volatile int s_failures;   // /status polls in a row the bridge didn't answer
bool mac_known_offline(void) { return s_failures >= 3; }

// One quick GET /status: does the bridge answer within timeout_ms? (an ask checks before saying
// the Mac is asleep, so a Mac that just woke isn't called offline)
bool mac_probe(int timeout_ms)
{
    if (!sync_connected()) return false;
    char url[160];
    snprintf(url, sizeof(url), "%s/status", sync_bridge_url());
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = timeout_ms };
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;
    sync_seal_t *seal = NULL;
    sync_http_auth(c, HTTP_METHOD_GET, url, false, &seal);
    bool ok = esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 &&
              esp_http_client_get_status_code(c) == 200;
    esp_http_client_cleanup(c);
    sync_http_done(&seal);
    if (ok) s_failures = 0;
    return ok;
}

static void poll_task(void *arg)
{
    static char body[BODY_MAX];
    char url[160];
    sync_seal_t *seal = NULL;
    int failures = 0;
    for (;;) {
        // 5 s when in use, 20 s when idle; a touch while idle polls again within 5 s
        int64_t since = 0;
        for (;;) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            since += 1000;
            bool busy = s_working || app_idle_ms() < ACTIVE_MS;
            if (since >= (busy ? POLL_MS : POLL_IDLE_MS)) break;
        }
        if (!sync_connected() || talk_busy()) {
            if (!sync_connected()) {
                s_online = false;
                forget();
            }
            continue;
        }
        snprintf(url, sizeof(url), "%s/status", sync_bridge_url());   // home or away, as of now
        esp_http_client_config_t cfg = { .url = url, .timeout_ms = 3000 };
        sync_http_tls(&cfg);
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        sync_http_auth(c, HTTP_METHOD_GET, url, false, &seal);
        bool ok = false;
        if (esp_http_client_open(c, 0) == ESP_OK) {
            esp_http_client_fetch_headers(c);
            if (esp_http_client_get_status_code(c) == 200) {
                int n = 0, k;
                while (n < BODY_MAX - 1 && (k = sync_http_read(c, seal, body + n, BODY_MAX - 1 - n)) > 0) n += k;
                body[n] = 0;
                if (sync_http_complete(seal) || n == BODY_MAX - 1) {
                    apply(body);
                    ok = true;
                }
            }
        }
        esp_http_client_cleanup(c);
        sync_http_done(&seal);
        if (ok) {
            if (failures >= 3) storage_event("mac: bridge answering again");
            failures = 0;
            s_failures = 0;
            s_online = true;
        } else if ((s_failures = ++failures) == 3) {   // bridge not running: stop showing old jobs
            storage_event("mac: bridge not answering /status (Wi-Fi up)");
            s_online = false;
            forget();
        }
    }
}

bool mac_online(void)
{
    return s_online;
}

void mac_status_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    xTaskCreatePinnedToCoreWithCaps(poll_task, "mac_status", 6144, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM);
}

#define GETTER(name, var) \
    const char *name(void) { static char out[sizeof(var)]; if (!s_lock) return ""; xSemaphoreTake(s_lock, portMAX_DELAY); \
        memcpy(out, var, sizeof(var)); xSemaphoreGive(s_lock); return out; }
GETTER(mac_task_name, s_task)
GETTER(mac_weather_kind, s_wkind)
GETTER(mac_weather_text, s_wtext)
GETTER(mac_suggestion, s_sugg)
GETTER(mac_done_text, s_done)

bool mac_working(void) { return s_working; }
int mac_task_count(void) { return s_count; }
