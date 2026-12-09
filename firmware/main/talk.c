#include "talk.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "app.h"
#include "audio.h"
#include "sync.h"
#include "wav.h"
#include "cJSON.h"
#include "nav.h"

static const char *TAG = "talk";
static volatile bool s_busy, s_released, s_working;
static volatile size_t s_total;
static char s_err[64];
static char s_show[96];
static char s_caption[2][96];          // double buffer: readers get a stable copy
static volatile int s_cap_idx;
static char s_session[17];
static char s_res_show[48], s_res_state[12];
static char s_heard[96];
static char s_answer[320];

#define MIN_SAMPLES (CONFIG_PUFFS_SAMPLE_RATE / 4)

bool talk_busy(void) { return s_busy; }
const char *talk_last_error(void) { return s_err; }
const char *talk_show_text(void) { return s_show; }
const char *talk_result_show(void) { return s_res_show; }
const char *talk_result_state(void) { return s_res_state; }
const char *talk_heard(void) { return s_heard; }
const char *talk_answer(void) { return s_answer; }
const char *talk_caption(void) { return s_caption[s_cap_idx]; }

static void fail(const char *msg)
{
    snprintf(s_err, sizeof(s_err), "%s", msg);
    ESP_LOGW(TAG, "%s", msg);
}

// Live captions: while you hold the button, ask the bridge every 0.7 s
// what it has heard so far (GET /partial) and show it in your chat bubble.
static void caption_task(void *arg)
{
    char url[200];
    snprintf(url, sizeof(url), "%s/partial?s=%s", CONFIG_PUFFS_BRIDGE_URL, s_session);
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = 1500, .keep_alive_enable = true };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    esp_http_client_set_header(c, "X-Puffs-Token", CONFIG_PUFFS_SYNC_TOKEN);
    static char last[208];
    last[0] = 0;
    while (s_busy && !s_released) {
        vTaskDelay(pdMS_TO_TICKS(700));
        if (s_released || esp_http_client_open(c, 0) != ESP_OK) continue;
        char text[208];
        int n = 0;
        if (esp_http_client_fetch_headers(c) >= 0 && esp_http_client_get_status_code(c) == 200)
            n = esp_http_client_read(c, text, sizeof(text) - 1);
        esp_http_client_close(c);
        if (n <= 0 || s_released) continue;
        text[n] = 0;
        if (strcmp(text, last)) {
            snprintf(last, sizeof(last), "%s", text);
            nav_chat_partial(text);
        }
    }
    esp_http_client_cleanup(c);
    vTaskDeleteWithCaps(NULL);
}

static void set_caption(const char *text, size_t n)
{
    int next = s_cap_idx ^ 1;
    if (n >= sizeof(s_caption[0])) n = sizeof(s_caption[0]) - 1;
    memcpy(s_caption[next], text, n);
    s_caption[next][n] = 0;
    if (strcmp(s_caption[next], s_caption[s_cap_idx]) == 0) return;
    s_cap_idx = next;
    app_post(EV_TALK_CAPTION, 0);
}

// One HTTP chunk of the upload.
static bool send_chunk(esp_http_client_handle_t c, const void *data, size_t len)
{
    char head[12];
    int h = snprintf(head, sizeof(head), "%x\r\n", (unsigned)len);
    return esp_http_client_write(c, head, h) == h &&
           (len == 0 || esp_http_client_write(c, data, len) == (int)len) &&
           esp_http_client_write(c, "\r\n", 2) == 2;
}

// Reads exactly n bytes (or fewer at the end of the stream).
static int read_full(esp_http_client_handle_t c, uint8_t *buf, int n)
{
    int got = 0, k;
    while (got < n && (k = esp_http_client_read(c, (char *)buf + got, n - got)) > 0) got += k;
    return got;
}

static bool play_reply(esp_http_client_handle_t c)
{
    static int16_t samples[1024];
    bool started = false;
    uint8_t hdr[4];
    while (read_full(c, hdr, 4) == 4) {
        uint8_t type = hdr[0];
        uint32_t len = hdr[1] | (hdr[2] << 8) | ((uint32_t)hdr[3] << 16);
        if (type == 'A') {
            while (len >= 2) {
                int want = len > sizeof(samples) ? sizeof(samples) : (len & ~1u);
                int got = read_full(c, (uint8_t *)samples, want);
                if (got <= 0) return started;
                if (!started) {
                    started = true;
                    s_working = false;   // talking now
                    app_post(EV_TALK_SPEAKING, 0);
                    audio_speaker_on(true);
                }
                audio_play(samples, got / 2);
                len -= got;
            }
            if (len) read_full(c, hdr, len);   // odd byte: skip
        } else {
            static char text[320];
            uint32_t keep = len < sizeof(text) - 1 ? len : sizeof(text) - 1;
            if (read_full(c, (uint8_t *)text, keep) != (int)keep) return started;
            for (uint32_t skip = len - keep; skip > 0;) {   // drop the rest of a long text
                uint8_t junk[32];
                int k = read_full(c, junk, skip > sizeof(junk) ? sizeof(junk) : skip);
                if (k <= 0) return started;
                skip -= k;
            }
            text[keep] = 0;
            if (type == 'P') {   // Claude is using a tool, not talking: laptop pose
                s_working = strcmp(text, "working") == 0;
            } else if (type == 'W') {   // "<ms>\t<sentence>": type it out while its audio plays
                char *tab = strchr(text, '\t');
                if (tab) nav_chat_say(tab + 1, atoi(text));
            } else if (type == 'T') {
                set_caption(text, keep);
                nav_chat_heard(text);
                snprintf(s_heard, sizeof(s_heard), "%.95s", text);
            } else if (type == 'Z') snprintf(s_answer, sizeof(s_answer), "%s", text);
            else if (type == 'R') {
                cJSON *r = cJSON_Parse(text);
                const cJSON *show = cJSON_GetObjectItem(r, "show"), *st = cJSON_GetObjectItem(r, "state");
                if (cJSON_IsString(show)) {
                    snprintf(s_res_show, sizeof(s_res_show), "%s", show->valuestring);
                    if (*s_res_show) set_caption(s_res_show, strlen(s_res_show));   // result replaces the echo
                }
                if (cJSON_IsString(st)) snprintf(s_res_state, sizeof(s_res_state), "%s", st->valuestring);
                cJSON_Delete(r);
            }
            else if (type == 'S') snprintf(s_show, sizeof(s_show), "%.95s", text);
            else ESP_LOGI(TAG, "ignoring frame '%c'", type);   // 'C' confirm: not used yet
        }
    }
    if (started) audio_speaker_on(false);
    return started;
}

static void talk_task(void *arg)
{
    int result = 0;
    s_err[0] = 0;
    s_show[0] = 0;
    s_res_show[0] = 0;
    s_res_state[0] = 0;
    s_heard[0] = 0;
    s_answer[0] = 0;
    char url[160];
    snprintf(url, sizeof(url), "%s/ask", CONFIG_PUFFS_BRIDGE_URL);
    esp_http_client_config_t cfg = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = 60000, .buffer_size = 4096 };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    esp_http_client_set_header(c, "Content-Type", "audio/wav");
    esp_http_client_set_header(c, "X-Puffs-Token", CONFIG_PUFFS_SYNC_TOKEN);
    esp_http_client_set_header(c, "X-Puffs-Session", s_session);

    if (!sync_connected()) {
        fail("Not on Wi-Fi");
    } else if (esp_http_client_open(c, -1) != ESP_OK) {   // -1: chunked upload
        fail("Can't reach the Mac bridge");
    } else {
        // WAV header with an open-ended length, then audio as it's captured
        uint8_t hdr[44];
        wav_make_header(hdr, CONFIG_PUFFS_SAMPLE_RATE, 1, 0x7FFFFFF0);
        bool ok = send_chunk(c, hdr, sizeof(hdr));
        xTaskCreateWithCaps(caption_task, "caption", 4096, NULL, 4, NULL, MALLOC_CAP_SPIRAM);   // stacks in PSRAM: internal RAM is for Wi-Fi
        size_t sent = 0;
        for (;;) {
            size_t have;
            const int16_t *buf = audio_ptt_peek(&have);
            bool released = s_released;
            if (released) have = s_total;
            if (ok && have > sent) {
                size_t n = have - sent;
                if (n > 4096) n = 4096;
                ok = send_chunk(c, buf + sent, n * sizeof(int16_t));
                sent += n;
                continue;
            }
            if (!ok || released) break;
            vTaskDelay(pdMS_TO_TICKS(60));
        }
        if (s_total < MIN_SAMPLES) {
            result = 2;   // just a tap-and-hold blip: drop it quietly
        } else if (!ok || !send_chunk(c, NULL, 0)) {
            fail("Upload failed");
        } else {
            int len = esp_http_client_fetch_headers(c);
            int status = esp_http_client_get_status_code(c);
            if (len < 0) {
                fail("No answer from the Mac");
            } else if (status != 200) {
                char m[48];
                snprintf(m, sizeof(m), status == 401 ? "Bridge says: bad token" : "Bridge error %d", status);
                fail(m);
            } else if (play_reply(c)) {
                result = 1;
            } else {
                fail("Empty reply");
            }
        }
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    s_busy = false;
    app_post(EV_TALK_DONE, result);
    vTaskDeleteWithCaps(NULL);
}

bool talk_start(void)
{
    if (s_busy) return false;
    s_busy = true;
    s_released = false;
    s_working = false;
    s_total = 0;
    s_cap_idx = 0;
    s_caption[0][0] = 0;
    snprintf(s_session, sizeof(s_session), "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
    if (xTaskCreateWithCaps(talk_task, "talk", 6144, NULL, 5, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_busy = false;
        return false;
    }
    return true;
}

void talk_finish(size_t total_samples)
{
    s_total = total_samples;
    s_released = true;
}

bool talk_working(void) { return s_working; }
