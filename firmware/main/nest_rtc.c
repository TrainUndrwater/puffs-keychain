// nest_rtc.h
#include "nest_rtc.h"
#include "sdkconfig.h"
#if CONFIG_PUFFS_LIVE_VOICE
#include <stdatomic.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_peer.h"
#include "esp_peer_default.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "h264_still.h"
#include "nest_logic.h"

static const char *TAG = "nestrtc";
#define SDP_MOST    8192
#define KEY_MOST    (512 * 1024)     // 46 to 225 KB measured on 22 Dec
#define VIDEO_CACHE (448 * 1024)     // holds a whole keyframe while its packets come in, and what follows it
#define OFFER_MS    5000
#define UP_MS       10000
#define KEY_MS      12000            // Google sends one every 1 to 3 s

static esp_peer_handle_t s_peer;
static char *s_offer;
static uint8_t *s_key;
static size_t s_key_n, s_key_cap;
static atomic_bool s_run, s_offer_ready, s_up, s_down, s_got, s_gone;
static uint32_t s_frames;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static int on_state(esp_peer_state_t st, void *ctx)
{
    ESP_LOGI(TAG, "state %d", (int)st);
    if (st == ESP_PEER_STATE_CONNECTED) atomic_store(&s_up, true);
    else if (st == ESP_PEER_STATE_DISCONNECTED || st == ESP_PEER_STATE_CONNECT_FAILED || st == ESP_PEER_STATE_CLOSED) atomic_store(&s_down, true);
    return 0;
}

static int on_msg(esp_peer_msg_t *m, void *ctx)
{
    if (m->type != ESP_PEER_MSG_TYPE_SDP || atomic_load(&s_offer_ready) || m->size <= 0 || m->size >= SDP_MOST) return 0;
    memcpy(s_offer, m->data, m->size);
    s_offer[m->size] = 0;
    atomic_store(&s_offer_ready, true);
    return 0;
}

// The first whole keyframe is kept, the rest dropped. Its three parts (SPS, PPS, picture) come in one piece or several
static int on_video(esp_peer_video_frame_t *f, void *ctx)
{
    if (!f || f->size <= 4 || atomic_load(&s_got)) return 0;
    s_frames++;
    const uint8_t *p = f->data;
    int at = !p[0] && !p[1] ? (p[2] == 1 ? 3 : !p[2] && p[3] == 1 ? 4 : 0) : 0;
    int kind = at ? p[at] & 31 : 0;
    if (kind == 7) s_key_n = 0;                     // a new one starts
    else if (!s_key_n || (kind != 8 && kind != 5 && kind != 6)) { s_key_n = 0; return 0; }
    if (s_key_n + f->size > KEY_MOST) { s_key_n = 0; return 0; }
    if (s_key_n + f->size > s_key_cap) {
        uint8_t *more = heap_caps_realloc(s_key, s_key_n + f->size, MALLOC_CAP_SPIRAM);
        if (!more) { s_key_n = 0; return 0; }
        s_key = more;
        s_key_cap = s_key_n + f->size;
    }
    memcpy(s_key + s_key_n, p, f->size);
    s_key_n += f->size;
    if (h264_still_is_key(s_key, s_key_n)) atomic_store(&s_got, true);
    return 0;
}
static int on_audio(esp_peer_audio_frame_t *f, void *ctx) { return 0; }   // Google wants it asked for; not listened to
static int on_data(esp_peer_data_frame_t *f, void *ctx) { return 0; }

static void rtc_task(void *arg)
{
    while (atomic_load(&s_run)) {
        esp_peer_main_loop(s_peer);
        vTaskDelay(pdMS_TO_TICKS(2));   // a keyframe is a burst of up to 190 packets and the socket holds few of them
    }
    ESP_LOGI(TAG, "stack left: %u bytes", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    atomic_store(&s_gone, true);
    vTaskDeleteWithCaps(NULL);
}

// until *flag, or false: given up, lost, or out of time
static bool wait(atomic_bool *flag, int ms, const nest_rtc_ask_t *ask, bool *stopped)
{
    for (int64_t end = now_ms() + ms; !atomic_load(flag); vTaskDelay(pdMS_TO_TICKS(20))) {
        if (ask->stop()) { *stopped = true; return false; }
        if (now_ms() > end || atomic_load(&s_down)) return false;
    }
    return true;
}

uint8_t *nest_rtc_key(const nest_rtc_ask_t *ask, size_t *n, nest_rtc_log_t *log)
{
    int64_t t0 = now_ms();
    bool stopped = false, task = false;
    uint8_t *key = NULL;
    *n = 0;
    *log = (nest_rtc_log_t){ .why = "no memory" };
    s_key = NULL;
    s_key_n = s_key_cap = 0;
    s_frames = 0;
    atomic_store(&s_offer_ready, false);
    atomic_store(&s_up, false);
    atomic_store(&s_down, false);
    atomic_store(&s_got, false);
    atomic_store(&s_gone, false);
    s_offer = heap_caps_malloc(SDP_MOST, MALLOC_CAP_SPIRAM);
    char *answer = heap_caps_malloc(SDP_MOST, MALLOC_CAP_SPIRAM), *fixed = heap_caps_malloc(SDP_MOST, MALLOC_CAP_SPIRAM);
    if (!s_offer || !answer || !fixed) goto out;
    esp_peer_default_cfg_t more = {
        .agent_recv_timeout = 100,
        .data_ch_cfg = { .send_cache_size = 4 * 1024, .recv_cache_size = 8 * 1024 },
        .rtp_cfg = { .audio_recv_jitter = { .cache_size = 16 * 1024 },
                     .video_recv_jitter = { .cache_size = VIDEO_CACHE, .cache_timeout = 600 },   // time for lost packets to come again
                     .send_pool_size = 4 * 1024, .send_queue_num = 8 },
        .max_candidates = 4,
    };
    esp_peer_cfg_t cfg = {
        .role = ESP_PEER_ROLE_CONTROLLING,
        .audio_info = { .codec = ESP_PEER_AUDIO_CODEC_OPUS, .sample_rate = 48000, .channel = 2 },
        .video_info = { .codec = ESP_PEER_VIDEO_CODEC_H264, .width = 1920, .height = 1080, .fps = 15 },
        .audio_dir = ESP_PEER_MEDIA_DIR_RECV_ONLY,
        .video_dir = ESP_PEER_MEDIA_DIR_RECV_ONLY,
        .no_auto_reconnect = true,
        .enable_data_channel = true,    // Google refuses an offer without one
        .manual_ch_create = true,
        .extra_cfg = &more, .extra_size = sizeof(more),
        .on_state = on_state, .on_msg = on_msg, .on_audio_data = on_audio, .on_video_data = on_video, .on_data = on_data,
    };
    if (esp_peer_open(&cfg, esp_peer_get_default_impl(), &s_peer) != ESP_PEER_ERR_NONE) { s_peer = NULL; log->why = "didn't open"; goto out; }
    atomic_store(&s_run, true);
    task = xTaskCreateWithCaps(rtc_task, "nestrtc", 24 * 1024, NULL, 7, NULL, MALLOC_CAP_SPIRAM) == pdPASS;
    if (!task) goto out;
    log->why = "no offer";
    if (esp_peer_new_connection(s_peer) != ESP_PEER_ERR_NONE || !wait(&s_offer_ready, OFFER_MS, ask, &stopped)) goto out;
    log->offer_ms = now_ms() - t0;
    if (!nest_offer_ok(s_offer)) {      // still sent: Google's word counts, and its refusal is logged too
        char shape[96];
        nest_offer_shape(s_offer, shape, sizeof(shape));
        ESP_LOGW(TAG, "an offer Google may not like: %s", shape);
    }
    log->why = "Google's answer";
    bool ok = ask->trade(s_offer, answer, SDP_MOST, ask->ctx);
    log->google_ms = now_ms() - t0 - log->offer_ms;
    if (!ok || nest_answer_fix(answer, fixed, SDP_MOST) <= 0) goto out;
    esp_peer_msg_t m = { .type = ESP_PEER_MSG_TYPE_SDP, .data = (uint8_t *)fixed, .size = strlen(fixed) };
    log->why = "answer not taken";
    if (esp_peer_send_msg(s_peer, &m) != ESP_PEER_ERR_NONE) goto out;
    log->why = "didn't connect";
    if (!wait(&s_up, UP_MS, ask, &stopped)) goto out;
    log->up_ms = now_ms() - t0;
    log->why = "no whole picture";
    if (!wait(&s_got, KEY_MS, ask, &stopped)) goto out;
    log->key_ms = now_ms() - t0;
    log->why = "";
out:
    atomic_store(&s_run, false);
    while (task && !atomic_load(&s_gone)) vTaskDelay(pdMS_TO_TICKS(5));
    if (s_peer) { esp_peer_close(s_peer); s_peer = NULL; }   // its half a megabyte back before the picture is decoded
    if (stopped) log->why = "stopped";
    if (atomic_load(&s_got) && !stopped) { key = s_key; *n = s_key_n; }
    else heap_caps_free(s_key);
    s_key = NULL;
    heap_caps_free(s_offer);
    s_offer = NULL;
    heap_caps_free(answer);
    heap_caps_free(fixed);
    ESP_LOGI(TAG, "closed after %d ms, %lu frames", (int)(now_ms() - t0), (unsigned long)s_frames);
    return key;
}
#endif
