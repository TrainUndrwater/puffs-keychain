// voices.c: Settings > Voices: the Mac's Kokoro voices, picked from the keychain.
// (the header, voices.h, describes how it is used)
#include "voices.h"
#include "sync.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs.h"
#include "cJSON.h"
#include "audio.h"
#include "talk.h"
#include "sdkconfig.h"

static const char *TAG = "voices";
#define MAX_VOICES 6
static char s_id[MAX_VOICES][24], s_name[MAX_VOICES][20];
static volatile int s_n, s_cur = -1;
static volatile bool s_busy;
static int s_pick;

int voices_count(void) { return s_n; }
const char *voices_name(int i) { return i >= 0 && i < s_n ? s_name[i] : ""; }
int voices_current(void) { return s_cur; }
bool voices_busy(void) { return s_busy; }

#if CONFIG_PUFFS_MILESTONE >= 5
static esp_http_client_handle_t client(const char *path, esp_http_client_method_t m, sync_seal_t **seal)
{
    char url[160];
    snprintf(url, sizeof(url), "%s%s", sync_bridge_url(), path);
    esp_http_client_config_t cfg = { .url = url, .method = m, .timeout_ms = 8000, .buffer_size = 2048 };
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    sync_http_auth(c, m, url, false, seal);
    return c;
}

static void list_task(void *arg)
{
    sync_seal_t *seal = NULL;
    esp_http_client_handle_t c = client("/voices", HTTP_METHOD_GET, &seal);
    char *buf = heap_caps_calloc(1, 1024, MALLOC_CAP_SPIRAM);
    int got = 0;
    if (c && buf && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 &&
        esp_http_client_get_status_code(c) == 200) {
        int k;
        while (got < 1023 && (k = sync_http_read(c, seal, buf + got, 1023 - got)) > 0) got += k;
    }
    if (c) esp_http_client_cleanup(c);
    sync_http_done(&seal);
    cJSON *j = got > 0 ? cJSON_Parse(buf) : NULL;
    const cJSON *arr = cJSON_GetObjectItem(j, "voices"), *cur = cJSON_GetObjectItem(j, "current");
    if (cJSON_IsArray(arr)) {
        int n = 0, ci = -1;
        const cJSON *v;
        cJSON_ArrayForEach(v, arr) {
            const cJSON *id = cJSON_GetObjectItem(v, "id"), *nm = cJSON_GetObjectItem(v, "name");
            if (n >= MAX_VOICES || !cJSON_IsString(id) || !cJSON_IsString(nm)) continue;
            snprintf(s_id[n], sizeof(s_id[n]), "%s", id->valuestring);
            snprintf(s_name[n], sizeof(s_name[n]), "%s", nm->valuestring);
            if (cJSON_IsString(cur) && !strcmp(cur->valuestring, id->valuestring)) ci = n;
            n++;
        }
        s_cur = ci;
        s_n = n;
        ESP_LOGI(TAG, "%d voices, current %s", n, ci >= 0 ? s_name[ci] : "?");
    } else {
        ESP_LOGW(TAG, "no voice list from the Mac");
    }
    cJSON_Delete(j);
    heap_caps_free(buf);
    s_busy = false;
    vTaskDelete(NULL);
}

static void pick_task(void *arg)
{
    int i = s_pick;
    char path[48];
    snprintf(path, sizeof(path), "/voice?id=%s", s_id[i]);
    sync_seal_t *seal = NULL;
    esp_http_client_handle_t c = client(path, HTTP_METHOD_POST, &seal);
    // the whole hello is fetched into PSRAM first, then played in one go:
    // playing it as it arrived stuttered whenever Wi-Fi hiccuped (owner, 9 Dec)
    const int cap = 16000 * 2 * 6;   // up to 6 s
    uint8_t *clip = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    bool ok = false, spk = false;
    int got = 0;
    if (c && clip && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 &&
        esp_http_client_get_status_code(c) == 200) {
        ok = true;
        s_cur = i;
        int k;
        while (got < cap && (k = sync_http_read(c, seal, (char *)clip + got, cap - got)) > 0) got += k;
    }
    if (got >= 2 && !talk_busy()) {   // an ask started meanwhile: don't talk over it
        spk = true;
        audio_speaker_on(true);
        audio_play((const int16_t *)clip, got / 2);
    }
    heap_caps_free(clip);
    if (spk) audio_speaker_on(false);
    if (c) esp_http_client_cleanup(c);
    sync_http_done(&seal);
    ESP_LOGI(TAG, "voice %s %s", s_name[i], ok ? "chosen" : "not set (Mac not answering)");
    s_busy = false;
    vTaskDelete(NULL);
}
#endif

void voices_refresh(void)
{
#if CONFIG_PUFFS_MILESTONE >= 5
    if (s_busy) return;
    s_busy = true;
    if (xTaskCreatePinnedToCoreWithCaps(list_task, "voices", 6144, NULL, 4, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) s_busy = false;
#endif
}

void voices_pick(int i)
{
#if CONFIG_PUFFS_MILESTONE >= 5
    if (s_busy || i < 0 || i >= s_n) return;
    s_busy = true;
    s_pick = i;
    if (xTaskCreatePinnedToCoreWithCaps(pick_task, "voice", 6144, NULL, 4, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) s_busy = false;
#endif
}

static int s_chat = -1;
bool voices_chat_replies(void)
{
    if (s_chat < 0) {
        // default on (owner, 10 Dec): one chat for home and Messages, over the
        // blurred pal. A new key, so the old "off" from 9 Dec doesn't carry over;
        // the Settings switch still brings back the home bubbles.
        uint8_t v = 1;
        nvs_handle_t n;
        if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "chatrep2", &v); nvs_close(n); }
        s_chat = v;
    }
    return s_chat;
}

void voices_set_chat_replies(bool on)
{
    s_chat = on;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) { nvs_set_u8(n, "chatrep2", on); nvs_commit(n); nvs_close(n); }
}
