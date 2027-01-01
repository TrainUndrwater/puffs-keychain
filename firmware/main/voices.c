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
#include "nav.h"
#include "live.h"
#include "live_app.h"
#include "live_kit.h"
#include "mac_status.h"
#include "ai_choice_logic.h"
#include "live_logic.h"   // LIVE_AGAIN_MAX_MS
#include "voice_clip.h"
#include "mac_status.h"
#include "use_log.h"
#include "esp_random.h"
#include <stdlib.h>
#include "sdkconfig.h"

static const char *TAG = "voices";
#define MAX_VOICES 6
static char s_id[MAX_VOICES][24], s_name[MAX_VOICES][20];
static volatile int s_n, s_cur = -1;
static volatile bool s_busy;
static int s_pick;
// a pick in progress (10 Dec): the check moves at once, dots while the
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
    // playing it as it arrived stuttered whenever Wi-Fi hiccuped (9 Dec)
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

// The main switch, Mac + Anthropic or OpenAI: Puffs' own setting (31 Dec, ai_choice_logic.h), so it works with the Mac off. The Mac
// runs mail, watches and cameras by it too: told when a check-in of its says otherwise (POST /model), never the other way round
#if CONFIG_PUFFS_LIVE_VOICE && CONFIG_PUFFS_MILESTONE >= 5
static ai_choice_t s_ai = { .mac = -1 };
static portMUX_TYPE s_ai_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile unsigned s_gpt_rev;
static volatile ai_say_t s_ai_say;
static const char *const AI_SAY[] = {
    [AI_SAY_NONE] = "",
    [AI_SAY_NOT_SAVED] = "Couldn't save that on Puffs yet. Trying again.",
    [AI_SAY_NO_WIFI] = "Set here. It's used once Wi-Fi is back.",
    [AI_SAY_CLAUDE_NO_MAC] = "Set here. Anthropic answers through your Mac, which isn't answering now.",
    [AI_SAY_GPT_NO_MAC] = "Set here. OpenAI still answers when you talk. The rest waits for your Mac.",
    [AI_SAY_GPT_NO_KEY] = "Set here. Puffs has no OpenAI key yet: it gets one from your Mac.",
    [AI_SAY_REFUSED] = "Set here, but your Mac couldn't switch. Its part stays as it was.",
};
static int64_t ai_ms(void) { return esp_timer_get_time() / 1000; }
bool voices_gpt(void) { return s_ai.gpt; }
unsigned voices_gpt_rev(void) { return s_gpt_rev; }
const char *voices_gpt_say(void) { return AI_SAY[s_ai_say]; }
void voices_gpt_load(void)
{
    nvs_handle_t n;
    uint8_t v = 0, own = 0;
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) {
        nvs_get_u8(n, "gptvoice", &v);
        nvs_get_u8(n, "gptmoved", &own);
        nvs_close(n);
    }
    portENTER_CRITICAL(&s_ai_mux);
    ai_load(&s_ai, v, own);
    portEXIT_CRITICAL(&s_ai_mux);
}
void voices_gpt_from_mac(bool on)      // any task, so nothing is saved here (voices_gpt_tick does)
{
    portENTER_CRITICAL(&s_ai_mux);
    const bool was = s_ai.gpt;
    ai_mac_said(&s_ai, on);
    if (s_ai.gpt != was) s_gpt_rev++;
    portEXIT_CRITICAL(&s_ai_mux);
}
void voices_ask_gpt(bool on)           // any task, as above
{
    portENTER_CRITICAL(&s_ai_mux);
    const bool moved = ai_pick(&s_ai, on);
    if (moved) s_gpt_rev++;
    portEXIT_CRITICAL(&s_ai_mux);
    if (moved) ESP_LOGI(TAG, "main switch: %s, picked on Puffs", on ? "GPT" : "Claude");
}
static volatile int s_pick_id;         // the Mac app's last pick taken (this boot)
void voices_gpt_picked(int id, const char *use)
{
    const bool gpt = !strcmp(use, "gpt");
    if (id == s_pick_id || (!gpt && strcmp(use, "claude"))) return;   // offered until this id is back there: a change made here since stays
    voices_ask_gpt(gpt);
    s_pick_id = id;
    storage_event("main switch: %s, picked in the Mac's app", gpt ? "GPT" : "Claude");
}
void voices_gpt_report(char *url, size_t n)
{
    const size_t k = strlen(url);
    if (!s_ai.own) return;             // nothing decided here yet
    int m = snprintf(url + k, n - k, "%cai=%s", strchr(url, '?') ? '&' : '?', voices_gpt() ? "gpt" : "claude");
    if (s_pick_id && m > 0 && k + m < n) snprintf(url + k + m, n - k - m, "&pick=%d", s_pick_id);
}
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
    const char *now = cJSON_GetStringValue(cJSON_GetObjectItem(j, "now"));
    portENTER_CRITICAL(&s_ai_mux);
    ai_ask_done(&s_ai, want, now, ai_ms());
    const bool refused = s_ai.refused;
    portEXIT_CRITICAL(&s_ai_mux);
    ESP_LOGI(TAG, "main switch: %s, the Mac %s", want ? "GPT" : "Claude", !now ? "didn't answer" : refused ? "refused" : "has it");
    cJSON_Delete(j);
    heap_caps_free(buf);
    vTaskDeleteWithCaps(NULL);
}
static void ai_save(void)
{
    const bool gpt = s_ai.gpt, again = s_ai.save_failed;
    nvs_handle_t n;
    esp_err_t e = nvs_open("puffs", NVS_READWRITE, &n);
    if (e == ESP_OK) {
        e = nvs_set_u8(n, "gptvoice", gpt);
        if (e == ESP_OK) e = nvs_set_u8(n, "gptmoved", AI_KEPT_OWN);   // last: without it the value is only the Mac's
        if (e == ESP_OK) e = nvs_commit(n);
        nvs_close(n);
    }
    portENTER_CRITICAL(&s_ai_mux);
    ai_save_done(&s_ai, gpt, e == ESP_OK, ai_ms());
    portEXIT_CRITICAL(&s_ai_mux);
    if (e != ESP_OK && !again) storage_event("main switch: not kept (%d), tried again every %d s", (int)e, AI_SAVE_AGAIN_MS / 1000);
    else if (e == ESP_OK) storage_event("main switch: %s kept on Puffs", gpt ? "GPT" : "Claude");
}
void voices_gpt_tick(void)             // the main task: a task with its stack in PSRAM can't write flash
{
    if (!talk_busy() && !live_busy()) {   // neither a flash write nor a request while a talk starts or runs
        if (ai_save_due(&s_ai, ai_ms()) && nav_still()) ai_save();   // (a flash write holds up drawing)
        if (sync_connected() && !mac_known_offline()) {
            portENTER_CRITICAL(&s_ai_mux);
            const bool ask = ai_ask_due(&s_ai, ai_ms()), gpt = s_ai.gpt;
            if (ask) s_ai.asking = true;
            portEXIT_CRITICAL(&s_ai_mux);
            if (ask && xTaskCreatePinnedToCoreWithCaps(model_task, "model", 6144, gpt ? (void *)1 : NULL, 4, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
                portENTER_CRITICAL(&s_ai_mux);
                ai_ask_done(&s_ai, gpt, NULL, ai_ms());
                portEXIT_CRITICAL(&s_ai_mux);
            }
        }
    }
    const ai_say_t say = ai_say(&s_ai, sync_connected(), mac_online(), live_kit_have());
    if (say != s_ai_say) { s_ai_say = say; s_gpt_rev++; }
}
#else
bool voices_gpt(void) { return false; }
unsigned voices_gpt_rev(void) { return 0; }
const char *voices_gpt_say(void) { return ""; }
void voices_gpt_load(void) {}
void voices_gpt_from_mac(bool on) { (void)on; }
void voices_ask_gpt(bool on) { (void)on; }
void voices_gpt_picked(int id, const char *use) { (void)id; (void)use; }
void voices_gpt_report(char *url, size_t n) { (void)url; (void)n; }
void voices_gpt_tick(void) {}
#endif

// A GPT voice's hello (21 Dec: a tap plays a short sample). The Mac keeps each one after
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
        const char *id = live_voice_id();
        char path[48];
        int64_t t0 = esp_timer_get_time();
        snprintf(path, sizeof(path), "/live/hello?voice=%s", id);
        char words[4];
        int16_t *card = NULL;              // from the card once it's there (31 Dec): the Mac isn't asked
        int got = clip ? voice_clip_load(id, VC_HELLO, words, sizeof(words), &card) * 2 : 0, k;
        const bool mine = card != NULL;
        if (mine) memcpy(clip, card, got);
        heap_caps_free(card);
        sync_seal_t *seal = NULL;
        esp_http_client_handle_t c = mine ? NULL : client(path, HTTP_METHOD_POST, &seal);
        if (c) esp_http_client_set_timeout_ms(c, 35000);   // the first time, the Mac has it made
        if (c && clip && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 &&
            esp_http_client_get_status_code(c) == 200)
            while (got < cap && (k = sync_http_read(c, seal, clip + got, cap - got)) > 0) got += k;
        const bool whole = c && got && sync_http_complete(seal);
        if (c) esp_http_client_cleanup(c);
        sync_http_done(&seal);
        bool free_to_play = !talk_busy() && !live_busy() && !audio_incognito();
        storage_event("hello: %s, %d ms of sound%s after %d ms, %s", live_voice_name(s_hello), got / 32, mine ? " from the card" : "", (int)((esp_timer_get_time() - t0) / 1000),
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
        if (whole) voice_clip_keep(id, VC_HELLO, "", (const int16_t *)clip, got / 2);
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
static int again_from_mac(const char *voice, const char *skip, bool text_only, char *words, int wcap, int *num, int16_t **pcm, bool *whole)
{
    *pcm = NULL; *num = -1; words[0] = 0; *whole = false;
    if (!sync_connected()) return -1;
    const int cap = 16000 * 2 * LIVE_AGAIN_MAX_MS / 1000 + 256;
    char *buf = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!buf) return -1;
    char path[96];
    snprintf(path, sizeof(path), "/live/again?voice=%s&skip=%s%s", voice, skip, text_only ? "&text=1" : "");
    sync_seal_t *seal = NULL;
    esp_http_client_handle_t c = client(path, HTTP_METHOD_POST, &seal);
    int got = 0, k;
    if (c && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 &&
        esp_http_client_get_status_code(c) == 200)
        while (got < cap && (k = sync_http_read(c, seal, buf + got, cap - got)) > 0) got += k;
    *whole = c && got && sync_http_complete(seal);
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
// The same from the card or the Mac. The Mac only while it may have a line the card doesn't: a new one costs a short paid
// call there and a request may start that, so nothing is asked ahead; the card fills as lines are needed (31 Dec)
static struct { char voice[16], words[VC_WORDS]; int num, n; } s_fresh;   // the line just come, not on the card yet (one "again" task at a time)
static char s_no_more[16];                // this voice: the Mac had nothing the card doesn't, this boot
int voices_again_fetch(const char *skip, bool text_only, char *words, int wcap, int *num, int16_t **pcm)
{
    const char *voice = live_voice_id();
    int last = -1, before = -1, i;
    sscanf(skip, "%d,%d", &last, &before);
    *pcm = NULL; *num = -1; words[0] = 0; s_fresh.n = 0;
    uint32_t have = voice_clip_mask(voice);
    if (!have || (!text_only && have != VC_ALL && strcmp(s_no_more, voice) && mac_online() && !sync_away())) {
        char more[64];
        bool whole;
        int k = snprintf(more, sizeof(more), "%s", skip);
        for (i = 0; i < VC_LINES; i++) if (have >> i & 1) k += snprintf(more + k, sizeof(more) - k, ",%d", i);
        int n = again_from_mac(voice, more, text_only, words, wcap, num, pcm, &whole);
        const bool there = n > 0 && *num >= 0 && *num < VC_LINES && (have >> *num & 1);
        if (n > 0 && !there && whole) {
            snprintf(s_fresh.voice, sizeof(s_fresh.voice), "%s", voice);
            snprintf(s_fresh.words, sizeof(s_fresh.words), "%s", words);
            s_fresh.num = *num < VC_LINES ? *num : -1;
            s_fresh.n = n;
        }
        if (!there && (n >= 0 || !have)) return n;   // (0 with a blank: the Mac holds it back)
        if (there) snprintf(s_no_more, sizeof(s_no_more), "%s", voice);
        heap_caps_free(*pcm);
        *pcm = NULL;
    }
    const int kept = __builtin_popcount(have);
    while ((i = voice_clip_choose(have, last, before, esp_random())) >= 0) {
        int n = voice_clip_load(voice, i, words, wcap, text_only ? NULL : pcm);
        if (n > 0) {
            use_log("say-again line %d from the card (%d there)", i, kept);
            *num = i;
            return text_only ? 0 : n;
        }
        have &= ~(1u << i);
    }
    *num = -1;
    words[0] = 0;
    return -1;
}
void voices_again_done(const int16_t *pcm)
{
    if (pcm && s_fresh.n) voice_clip_keep(s_fresh.voice, s_fresh.num, s_fresh.words, pcm, s_fresh.n);
    s_fresh.n = 0;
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
void voices_again_done(const int16_t *pcm) { (void)pcm; }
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

// Replies always open in chat (19 Dec: the "Replies in chat" switch is gone): see voices.h

