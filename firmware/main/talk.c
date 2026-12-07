#include "talk.h"
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "app.h"
#include "audio.h"
#include "sync.h"
#include "wav.h"

static const char *TAG = "talk";
static volatile bool s_busy;
static const int16_t *s_q;
static size_t s_qn;
static char s_err[64];
static char s_show[96];   // text the bridge wants on screen (e.g. the weather)

bool talk_busy(void) { return s_busy; }
const char *talk_last_error(void) { return s_err; }
const char *talk_show_text(void) { return s_show; }

static void fail(const char *msg)
{
    snprintf(s_err, sizeof(s_err), "%s", msg);
    ESP_LOGW(TAG, "%s", msg);
}


static void talk_task(void *arg)
{
    bool ok = false;
    s_err[0] = 0;
    char url[160];
    snprintf(url, sizeof(url), "%s/ask", CONFIG_PUFFS_BRIDGE_URL);

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 60000,          // Claude + speech can take a while
        .buffer_size = 4096,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    uint32_t bytes = s_qn * sizeof(int16_t);
    uint8_t hdr[44];
    wav_make_header(hdr, CONFIG_PUFFS_SAMPLE_RATE, 1, bytes);
    esp_http_client_set_header(c, "Content-Type", "audio/wav");
    esp_http_client_set_header(c, "X-Puffs-Token", CONFIG_PUFFS_SYNC_TOKEN);

    if (!sync_connected()) {
        fail("Not on Wi-Fi");
    } else if (esp_http_client_open(c, 44 + bytes) != ESP_OK) {
        fail("Can't reach the Mac bridge");
    } else {
        // send the question
        bool sent = esp_http_client_write(c, (const char *)hdr, 44) == 44;
        const uint8_t *p = (const uint8_t *)s_q;
        for (uint32_t off = 0; sent && off < bytes;) {
            int k = esp_http_client_write(c, (const char *)p + off, (bytes - off) > 4096 ? 4096 : bytes - off);
            if (k <= 0) sent = false;
            else off += k;
        }
        int len = sent ? esp_http_client_fetch_headers(c) : -1;
        int status = esp_http_client_get_status_code(c);
        char *show = NULL;
        s_show[0] = 0;
        if (esp_http_client_get_header(c, "X-Puffs-Show", &show) == ESP_OK && show) {
            snprintf(s_show, sizeof(s_show), "%s", show);
        }
        if (!sent || len < 0) {
            fail("Upload failed");
        } else if (status != 200) {
            char m[48];
            snprintf(m, sizeof(m), status == 401 ? "Bridge says: bad token" : "Bridge error %d", status);
            fail(m);
        } else {
            // stream the spoken reply straight to the speaker
            // buf[0] may hold one byte carried over from the previous read,
            // so samples never get split across reads.
            static int16_t samples[2048];
            uint8_t *buf = (uint8_t *)samples;
            size_t carry = 0;
            size_t skip = 44;   // the bridge always sends a plain 44-byte header
            bool started = false;
            int n;
            while ((n = esp_http_client_read(c, (char *)buf + carry, sizeof(samples) - carry)) > 0) {
                size_t have = carry + n;
                size_t start = 0;
                if (skip) {
                    size_t s = have < skip ? have : skip;
                    skip -= s;
                    start = s;
                }
                size_t avail = have - start;
                size_t whole = avail & ~(size_t)1;
                if (whole) {
                    if (!started) {
                        started = true;
                        app_post(EV_TALK_SPEAKING, 0);
                        audio_speaker_on(true);
                    }
                    if (start) memmove(buf, buf + start, whole);   // keep 2-byte alignment
                    audio_play(samples, whole / 2);
                }
                carry = avail - whole;
                if (carry) buf[0] = buf[start + whole];
            }
            if (started) audio_speaker_on(false);
            ok = started;
            if (!ok) fail("Empty reply");
        }
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    s_busy = false;
    app_post(EV_TALK_DONE, ok);
    vTaskDelete(NULL);
}

bool talk_ask(const int16_t *samples, size_t n)
{
    if (s_busy || !samples || n < CONFIG_PUFFS_SAMPLE_RATE / 4) return false;   // < 0.25 s: ignore
    s_busy = true;
    s_q = samples;
    s_qn = n;
    if (xTaskCreate(talk_task, "talk", 6144, NULL, 5, NULL) != pdPASS) {
        s_busy = false;
        return false;
    }
    return true;
}
