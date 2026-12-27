// voices.c: Settings > Voices: the Mac's Kokoro voices, picked from the keychain.
// (the header, voices.h, describes how it is used)
#include "storage.h"
#include "voices.h"
#include "sync.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "cJSON.h"
#include "audio.h"
#include "talk.h"
#include "nvs.h"
#include "live.h"
#include "live_app.h"
#include "live_logic.h"   // LIVE_AGAIN_MAX_MS
#include <stdlib.h>
#include "sdkconfig.h"

static const char *TAG = "voices";
#define MAX_VOICES 6
static char s_id[MAX_VOICES][24], s_name[MAX_VOICES][20];
static volatile int s_n, s_cur = -1;
static volatile bool s_busy;
static int s_pick;
// a pick in progress (owner, 10 Dec): the check moves at once, dots while the
// Mac makes the hello, a sound wave while it plays; a newer tap wins
static volatile int s_pending = -1, s_phase;   // phase: 0 none, 1 loading, 2 playing
static volatile unsigned s_gen;
static char s_fail[48];
static volatile int64_t s_fail_until;

int voices_count(void) { return s_n; }
const char *voices_name(int i) { return i >= 0 && i < s_n ? s_name[i] : ""; }
int voices_current(void) { return s_cur; }
bool voices_busy(void) { return s_busy; }
int voices_shown_current(void) { return s_pending >= 0 ? s_pending : s_cur; }
int voices_pending(void) { return s_pending; }
int voices_phase(void) { return s_pending >= 0 ? s_phase : 0; }
const char *voices_failed(void) { return esp_timer_get_time() < s_fail_until ? s_fail : ""; }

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
    vTaskDeleteWithCaps(NULL);   // (vTaskDelete never gives a WithCaps task back)
}

static void pick_task(void *arg)
{
    int i = (int)(intptr_t)arg;
    unsigned gen = s_gen;
    int64_t t0 = esp_timer_get_time();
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
        int k;
        while (got < cap && (k = sync_http_read(c, seal, (char *)clip + got, cap - got)) > 0) got += k;
    }
    bool late = esp_timer_get_time() - t0 > 8000000;   // more than 8 s: treat it as not loaded
    if (gen != s_gen) {
        ok = false;   // another voice was tapped meanwhile: that one wins
    } else if (!ok || late) {
        ok = false;
        snprintf(s_fail, sizeof(s_fail), "Couldn't load %s", s_name[i]);
        s_fail_until = esp_timer_get_time() + 2000000;
        s_pending = -1;   // the check goes back to the voice you had
        s_phase = 0;
    } else {
        s_cur = i;
        if (got >= 2 && !talk_busy()) {   // an ask started meanwhile: don't talk over it
            s_phase = 2;                  // the sound wave while it says hello
            spk = true;
            audio_speaker_sample(true);   // no echo canceller for a sample (17 Dec)
            audio_play((const int16_t *)clip, got / 2);
        }
        if (gen == s_gen) { s_pending = -1; s_phase = 0; }
    }
    heap_caps_free(clip);
    if (spk) audio_speaker_sample(false);
    if (c) esp_http_client_cleanup(c);
    sync_http_done(&seal);
    ESP_LOGI(TAG, "voice %s %s after %lld ms", s_name[i], ok ? "chosen" : gen != s_gen ? "overtaken by another pick" :
             "not set (Mac not answering or too slow)", (esp_timer_get_time() - t0) / 1000);
    if (gen == s_gen) s_busy = false;
    vTaskDeleteWithCaps(NULL);   // (vTaskDelete never gives a WithCaps task back)
}
#endif

// The main switch, Mac + Claude or GPT (owner, 21 Dec 11:24 AM: "this master toggle"). The Mac holds it: it runs mail,
// watches and cameras by it too. Here is only what the Mac last said, kept over a restart for before the first check-in
static volatile int s_gpt = -1, s_gpt_want = -1;   // want: asked for, the Mac hasn't answered
static volatile bool s_moved, s_mac_has_it;       // moved: a GPT picked here before the Mac had the switch was handed over (once)
static volatile unsigned s_gpt_rev;
#if CONFIG_PUFFS_LIVE_VOICE
static void model_ask(bool on);
#endif
static char s_gpt_say[120];
bool voices_gpt(void)
{
#if CONFIG_PUFFS_LIVE_VOICE
    if (s_gpt < 0) {
        nvs_handle_t n;
        uint8_t v = 0;
        if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "gptvoice", &v); nvs_close(n); }
        s_gpt = v == 1;
    }
    return s_gpt == 1;
#else
    return false;
#endif
}
unsigned voices_gpt_rev(void) { return s_gpt_rev; }
const char *voices_gpt_say(void) { return s_gpt_want == 1 ? "Switching to OpenAI" : s_gpt_want == 0 ? "Switching to Mac + Anthropic" : s_gpt_say; }
void voices_gpt_from_mac(bool on)      // any task, so nothing is saved here (voices_gpt_tick does)
{
    s_mac_has_it = true;
    if (!s_moved || s_gpt_want >= 0 || s_gpt == on) return;   // being changed here: the Mac's answer to that decides
    s_gpt = on;
    s_gpt_say[0] = 0;
    s_gpt_rev++;
}
void voices_gpt_tick(void)             // the main task: a task with its stack in PSRAM can't write flash
{
#if CONFIG_PUFFS_LIVE_VOICE
    static int saved = -1;
    static bool read, kept;            // is the hand-over done, and is that saved
    nvs_handle_t m;
    if (!read) {
        uint8_t v = 0;
        if (nvs_open("puffs", NVS_READONLY, &m) == ESP_OK) { nvs_get_u8(m, "gptmoved", &v); nvs_close(m); }
        read = true;
        kept = v == 1;
        s_moved = kept || !voices_gpt();   // nothing picked here: nothing to hand over
    }
    if (!s_moved && s_mac_has_it) {        // each check-in until the Mac has answered
        s_mac_has_it = false;
        model_ask(true);
    }
    if (s_moved && !kept) {
        if (nvs_open("puffs", NVS_READWRITE, &m) == ESP_OK) { nvs_set_u8(m, "gptmoved", 1); nvs_commit(m); nvs_close(m); }
        kept = true;
    }
    int now = voices_gpt();
    if (now == saved) return;
    nvs_handle_t n;
    uint8_t v = 0;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) {
        nvs_get_u8(n, "gptvoice", &v);
        if (v != now) { nvs_set_u8(n, "gptvoice", now); nvs_commit(n); }
        nvs_close(n);
    }
    saved = now;
#endif
}
#if CONFIG_PUFFS_LIVE_VOICE && CONFIG_PUFFS_MILESTONE >= 5
static void model_task(void *arg)
{
    bool want = arg != NULL;
    sync_seal_t *seal = NULL;
    esp_http_client_handle_t c = client(want ? "/model?use=gpt" : "/model?use=claude", HTTP_METHOD_POST, &seal);
    char *buf = heap_caps_calloc(1, 512, MALLOC_CAP_SPIRAM);
    int got = 0, k;
    if (c && buf && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 &&
        esp_http_client_get_status_code(c) == 200)
        while (got < 511 && (k = sync_http_read(c, seal, buf + got, 511 - got)) > 0) got += k;
    if (c) esp_http_client_cleanup(c);
    sync_http_done(&seal);
    cJSON *j = got > 0 ? cJSON_Parse(buf) : NULL;
    const char *now = cJSON_GetStringValue(cJSON_GetObjectItem(j, "now")), *say = cJSON_GetStringValue(cJSON_GetObjectItem(j, "say"));
    bool ok = now && !strcmp(now, want ? "gpt" : "claude");
    if (ok) s_gpt = want;
    else snprintf(s_gpt_say, sizeof(s_gpt_say), "%s", now && say ? say : "Your Mac didn't answer, so nothing changed.");
    ESP_LOGI(TAG, "main switch: %s %s", want ? "GPT" : "Claude", ok ? "on" : "not set");
    cJSON_Delete(j);
    heap_caps_free(buf);
    if (now) s_moved = true;           // the Mac has answered, yes or no: from here on it decides
    s_gpt_want = -1;
    s_gpt_rev++;
    vTaskDeleteWithCaps(NULL);
}
static void model_ask(bool on)
{
    if (s_gpt_want >= 0) return;
    s_gpt_say[0] = 0;
    s_gpt_want = on;
    s_gpt_rev++;
    if (xTaskCreatePinnedToCoreWithCaps(model_task, "model", 6144, on ? (void *)1 : NULL, 4, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) s_gpt_want = -1;
}
void voices_ask_gpt(bool on) { if (on != voices_gpt()) model_ask(on); }
#else
void voices_ask_gpt(bool on) { (void)on; }
#endif

// A GPT voice's hello (owner's mock-up, 21 Dec: a tap plays a short sample). The Mac keeps each one after
// its first time, which is a short paid call: so one request at a time, and never again while one waits
static volatile int s_hello = -1, s_hello_phase;
int voices_hello_pending(void) { return s_hello; }
int voices_hello_phase(void) { return s_hello >= 0 ? s_hello_phase : 0; }
#if CONFIG_PUFFS_LIVE_VOICE && CONFIG_PUFFS_MILESTONE >= 5
static volatile int s_hello_next = -1;     // tapped while another was on its way: that one is next
static void hello_task(void *arg)
{
    const int cap = 16000 * 2 * 8;
    char *clip = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    for (;;) {
        char path[48];
        int64_t t0 = esp_timer_get_time();
        snprintf(path, sizeof(path), "/live/hello?voice=%s", live_voice_id());
        sync_seal_t *seal = NULL;
        esp_http_client_handle_t c = client(path, HTTP_METHOD_POST, &seal);
        if (c) esp_http_client_set_timeout_ms(c, 35000);   // the first time, the Mac has it made
        int got = 0, k;
        if (c && clip && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 &&
            esp_http_client_get_status_code(c) == 200)
            while (got < cap && (k = sync_http_read(c, seal, clip + got, cap - got)) > 0) got += k;
        if (c) esp_http_client_cleanup(c);
        sync_http_done(&seal);
        bool free_to_play = !talk_busy() && !live_busy() && !audio_incognito();
        storage_event("hello: %s, %d ms of sound after %d ms, %s", live_voice_name(s_hello), got / 32, (int)((esp_timer_get_time() - t0) / 1000),
                      got < 2 ? "nothing came" : s_hello_next >= 0 ? "another was tapped" : free_to_play ? "playing" : "not played: a call or Silent");
        if (got < 2) {
            snprintf(s_fail, sizeof(s_fail), "Couldn't play %s", live_voice_name(s_hello));
            s_fail_until = esp_timer_get_time() + 3000000;
        } else if (s_hello_next < 0 && free_to_play) {
            s_hello_phase = 2;
            audio_speaker_sample(true);
            audio_play((const int16_t *)clip, got / 2);
            audio_speaker_sample(false);
        }
        int next = s_hello_next;
        s_hello_next = -1;
        if (next < 0 || !free_to_play) break;
        s_hello_phase = 1;
        s_hello = next;
    }
    heap_caps_free(clip);
    s_hello = -1;
    vTaskDeleteWithCaps(NULL);
}
// A say-again line from the Mac (/live/again): its number and words, and its sound unless text_only (16 kHz PCM in
// PSRAM, *pcm, the caller frees). Samples, 0 for words alone, -1 when none came (no Mac, none made, no memory)
int voices_again_fetch(const char *skip, bool text_only, char *words, int wcap, int *num, int16_t **pcm)
{
    *pcm = NULL; *num = -1; words[0] = 0;
    if (!sync_connected()) return -1;
    const int cap = 16000 * 2 * LIVE_AGAIN_MAX_MS / 1000 + 256;
    char *buf = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!buf) return -1;
    char path[96];
    snprintf(path, sizeof(path), "/live/again?voice=%s&skip=%s%s", live_voice_id(), skip, text_only ? "&text=1" : "");
    sync_seal_t *seal = NULL;
    esp_http_client_handle_t c = client(path, HTTP_METHOD_POST, &seal);
    int got = 0, k;
    if (c && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 &&
        esp_http_client_get_status_code(c) == 200)
        while (got < cap && (k = sync_http_read(c, seal, buf + got, cap - got)) > 0) got += k;
    if (c) esp_http_client_cleanup(c);
    sync_http_done(&seal);
    char *nl = got > 2 ? memchr(buf, '\n', got < 300 ? got : 300) : NULL;
    if (!nl) { heap_caps_free(buf); return -1; }
    *nl = 0;
    char *sp = strchr(buf, ' ');
    *num = atoi(buf);
    snprintf(words, wcap, "%s", sp ? sp + 1 : "");
    int bytes = (int)(got - (nl + 1 - buf)) & ~1;
    if (text_only || bytes < 3200) { heap_caps_free(buf); return 0; }   // (under 0.1 s: words alone)
    memmove(buf, nl + 1, bytes);       // (aligned for int16 again)
    *pcm = (int16_t *)buf;
    return bytes / 2;
}

void voices_gpt_hello(int i)
{
    if (audio_incognito()) {   // chosen, and it says why there's no sound
        snprintf(s_fail, sizeof(s_fail), "Silent is on");
        s_fail_until = esp_timer_get_time() + 2000000;
    }
    if (s_busy || audio_incognito() || talk_busy() || live_busy() || !sync_connected()) return;
    if (s_hello >= 0) { if (i != s_hello || s_hello_phase == 2) s_hello_next = i; return; }
    s_hello_phase = 1;
    s_hello_next = -1;
    s_hello = i;
    if (xTaskCreatePinnedToCoreWithCaps(hello_task, "hello", 6144, NULL, 4, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) s_hello = -1;
}
#else
void voices_gpt_hello(int i) { (void)i; }
int voices_again_fetch(const char *skip, bool text_only, char *words, int wcap, int *num, int16_t **pcm)
{ (void)skip; (void)text_only; (void)wcap; words[0] = 0; *num = -1; *pcm = NULL; return -1; }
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
    if (i < 0 || i >= s_n || i == s_pending) return;
    if (s_busy && s_pending < 0) return;   // the list is still loading
    s_busy = true;
    s_pick = i;
    s_gen++;              // a pick still loading is overtaken by this one
    s_pending = i;        // the check moves now
    s_phase = 1;          // dots until the hello arrives
    s_fail_until = 0;
    if (xTaskCreatePinnedToCoreWithCaps(pick_task, "voice", 6144, (void *)(intptr_t)i, 4, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_busy = false;
        s_pending = -1;
        s_phase = 0;
    }
#endif
}

// Replies always open in chat (owner, 19 Dec 7:51 AM: the "Replies in chat" switch is gone): see voices.h

