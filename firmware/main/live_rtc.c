// live_rtc.h with Espressif's esp_peer (WebRTC) and esp_audio_codec (Opus). Two
// tasks, only during a call, stacks in PSRAM: "livertc" runs the connection and unpacks
// what OpenAI says; "livemic" packs what you say. Memory the library asks for comes from PSRAM too
// (media_lib_* below), so a call leaves the little internal RAM to Wi-Fi and the screen.
#include "live_rtc.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sync.h"      // sync_rssi_min: the call's weakest signal in its closing line
#include "use_log.h"
#include "esp_opus_dec.h"
#include "esp_opus_enc.h"
#include "esp_peer.h"
#include "esp_peer_default.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "live_logic.h"
#include "sdkconfig.h"

#if CONFIG_PUFFS_LIVE_VOICE
static const char *TAG = "livertc";
#define RATE       16000
#define FRAME      320          // 20 ms
#define MIC_RING   4096         // 256 ms: the encoder may be held up for a moment
#define PCM_MOST   1920         // 120 ms, the longest an Opus packet can be
#define SDP_MOST   8192
#define BITRATE    24000        // plenty for speech at 16 kHz

static esp_peer_handle_t s_peer;
static void *s_enc, *s_dec;
static live_rtc_events_t s_ev;
static live_ring_t s_mic;
static int16_t *s_pcm, *s_in;
static uint8_t *s_packet;
static int s_packet_n;
static char *s_offer;
static atomic_bool s_run, s_offer_ready, s_connected;
static atomic_int s_events_id = -1;     // the "oai-events" channel's stream, once open
static atomic_int s_tasks;
static TaskHandle_t s_mic_th;
static uint32_t s_sent, s_got;
// 27 Dec: "mic data never left" vs "sent but unheard": what failed to go, what came in (esp_peer keeps no loss stats)
static uint32_t s_send_fail, s_unsent, s_rx, s_bad;
static atomic_llong s_rx_ms;   // the last sound or event in (the call's link watch, live_chat)
int64_t live_rtc_rx_ms(void) { return atomic_load(&s_rx_ms); }

// esp_peer's own allocations (it declares these weak)
void *media_lib_malloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
void *media_lib_calloc(size_t n, size_t each) { return heap_caps_calloc(n, each, MALLOC_CAP_SPIRAM); }
void *media_lib_realloc(void *p, size_t n) { return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM); }
void media_lib_free(void *p) { heap_caps_free(p); }

// Which step the link got to, and when (28 Dec 8:51: 20 s with no link and nothing to say where it stuck)
static atomic_int s_step;
static int s_step_ms[ESP_PEER_STATE_CONNECTED + 1];   // ms after the opening
static int s_end_state;                              // 1 or 8: it gave up by itself; -1: no
static int s_answer_ms;
static int64_t s_opened_ms;
static int since_open(void) { return (int)(esp_timer_get_time() / 1000 - s_opened_ms); }

static int on_state(esp_peer_state_t st, void *ctx)
{
    if ((int)st >= ESP_PEER_STATE_NEW_CONNECTION && (int)st <= ESP_PEER_STATE_CONNECTED && (int)st > atomic_load(&s_step)) {
        s_step_ms[st] = since_open();
        atomic_store(&s_step, (int)st);
    } else if (st == ESP_PEER_STATE_DISCONNECTED || st == ESP_PEER_STATE_CONNECT_FAILED) {
        if (atomic_load(&s_run) && s_end_state < 0) s_end_state = (int)st;
    }
    ESP_LOGI(TAG, "state %d", (int)st);
    if (st == ESP_PEER_STATE_CONNECTED) {
        atomic_store(&s_connected, true);
        s_ev.up();
    } else if (st == ESP_PEER_STATE_DATA_CHANNEL_CONNECTED) {
        esp_peer_data_channel_cfg_t ch = { .type = ESP_PEER_DATA_CHANNEL_RELIABLE, .ordered = true, .label = "oai-events" };
        esp_peer_create_data_channel(s_peer, &ch);
    } else if (st == ESP_PEER_STATE_DISCONNECTED || st == ESP_PEER_STATE_CONNECT_FAILED || st == ESP_PEER_STATE_CLOSED) {
        atomic_store(&s_connected, false);
        if (atomic_load(&s_run)) s_ev.down();
    }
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

static int on_channel_open(esp_peer_data_channel_info_t *ch, void *ctx)
{
    if (ch && ch->label && !strcmp(ch->label, "oai-events")) atomic_store(&s_events_id, ch->stream_id);
    return 0;
}

static int on_channel_close(esp_peer_data_channel_info_t *ch, void *ctx)
{
    if (ch && ch->label && !strcmp(ch->label, "oai-events")) atomic_store(&s_events_id, -1);
    return 0;
}

static int on_data(esp_peer_data_frame_t *f, void *ctx)
{
    atomic_store(&s_rx_ms, esp_timer_get_time() / 1000);
    if (!s_ev.event || !f || !f->data || f->size <= 0 || f->size > 65536) return 0;
    char *j = heap_caps_malloc(f->size + 1, MALLOC_CAP_SPIRAM);
    if (!j) return 0;
    memcpy(j, f->data, f->size);
    j[f->size] = 0;
    s_ev.event(j, f->size);
    heap_caps_free(j);
    return 0;
}

bool live_rtc_send(const char *json)
{
    int id = atomic_load(&s_events_id);
    if (!s_peer || id < 0 || !atomic_load(&s_connected)) return false;
    esp_peer_data_frame_t f = { .type = ESP_PEER_DATA_CHANNEL_STRING, .stream_id = (uint16_t)id,
                                .data = (uint8_t *)json, .size = (int)strlen(json) };
    return esp_peer_send_data(s_peer, &f) == ESP_PEER_ERR_NONE;
}

static int on_audio(esp_peer_audio_frame_t *f, void *ctx)
{
    if (f->size <= 0) return 0;
    atomic_store(&s_rx_ms, esp_timer_get_time() / 1000);
    s_rx++;
    esp_audio_dec_in_raw_t in = { .buffer = f->data, .len = f->size };
    esp_audio_dec_out_frame_t out = { .buffer = (uint8_t *)s_pcm, .len = PCM_MOST * sizeof(int16_t) };
    esp_audio_dec_info_t info;
    if (esp_opus_dec_decode(s_dec, &in, &out, &info) == ESP_AUDIO_ERR_OK && out.decoded_size) {
        s_got++;
        s_ev.sound(s_pcm, out.decoded_size / sizeof(int16_t));
    } else {
        s_bad++;
    }
    return 0;
}

static void rtc_task(void *arg)
{
    while (atomic_load(&s_run)) {
        esp_peer_main_loop(s_peer);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_LOGI(TAG, "stack left: connection %u bytes", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    atomic_fetch_sub(&s_tasks, 1);
    vTaskDeleteWithCaps(NULL);
}

static void mic_task(void *arg)
{
    uint32_t pts = 0;
    while (atomic_load(&s_run)) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        while (atomic_load(&s_run) && s_mic.w - s_mic.r >= FRAME) {
            live_ring_get(&s_mic, s_in, FRAME);
            esp_audio_enc_in_frame_t in = { .buffer = (uint8_t *)s_in, .len = FRAME * sizeof(int16_t) };
            esp_audio_enc_out_frame_t out = { .buffer = s_packet, .len = s_packet_n };
            pts += 20;
            if (esp_opus_enc_process(s_enc, &in, &out) != ESP_AUDIO_ERR_OK || !out.encoded_bytes) continue;
            esp_peer_audio_frame_t f = { .pts = pts, .data = s_packet, .size = out.encoded_bytes };
            if (!atomic_load(&s_connected)) s_unsent++;
            else if (esp_peer_send_audio(s_peer, &f) == ESP_PEER_ERR_NONE) s_sent++;
            else s_send_fail++;
        }
    }
    ESP_LOGI(TAG, "stack left: microphone %u bytes", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    atomic_fetch_sub(&s_tasks, 1);
    vTaskDeleteWithCaps(NULL);
}

static bool codecs(void)
{
    esp_opus_enc_config_t e = {
        .sample_rate = RATE, .channel = 1, .bits_per_sample = 16, .bitrate = BITRATE,
        .frame_duration = ESP_OPUS_ENC_FRAME_DURATION_20_MS, .application_mode = ESP_OPUS_ENC_APPLICATION_VOIP,
        .complexity = 0, .enable_vbr = true };
    esp_opus_dec_cfg_t d = { .sample_rate = RATE, .channel = 1, .frame_duration = ESP_OPUS_DEC_FRAME_DURATION_INVALID,
                             .enable_plc = true };
    int in = 0;
    if (esp_opus_enc_open(&e, sizeof(e), &s_enc) != ESP_AUDIO_ERR_OK) return false;
    if (esp_opus_dec_open(&d, sizeof(d), &s_dec) != ESP_AUDIO_ERR_OK) return false;
    if (esp_opus_enc_get_frame_size(s_enc, &in, &s_packet_n) != ESP_AUDIO_ERR_OK || in != FRAME * (int)sizeof(int16_t)) return false;
    s_packet = heap_caps_malloc(s_packet_n, MALLOC_CAP_SPIRAM);
    return s_packet != NULL;
}

bool live_rtc_open(const live_rtc_events_t *ev)
{
    s_ev = *ev;
    s_sent = s_got = s_send_fail = s_unsent = s_rx = s_bad = 0;
    atomic_store(&s_rx_ms, 0);
    atomic_store(&s_step, 0);
    memset(s_step_ms, 0, sizeof(s_step_ms));
    s_end_state = s_answer_ms = -1;
    s_opened_ms = esp_timer_get_time() / 1000;
    atomic_store(&s_offer_ready, false);
    atomic_store(&s_connected, false);
    atomic_store(&s_events_id, -1);
    // taken once and kept (21 Dec 7:20 PM: calls left PSRAM in pieces, largest 288 KB, and the camera clip after one
    // had no room): the same blocks every call, never freed and taken again
    static int16_t *mic_buf;
    if (!mic_buf) mic_buf = heap_caps_malloc(MIC_RING * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    s_mic = (live_ring_t){ .buf = mic_buf, .cap = MIC_RING };
    if (!s_pcm) s_pcm = heap_caps_malloc(PCM_MOST * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!s_in) s_in = heap_caps_malloc(FRAME * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!s_offer) s_offer = heap_caps_malloc(SDP_MOST, MALLOC_CAP_SPIRAM);
    if (!s_mic.buf || !s_pcm || !s_in || !s_offer || !codecs()) { ESP_LOGW(TAG, "no memory for the call"); goto bad; }

    esp_peer_default_cfg_t more = {   // the library's own defaults are 400-900 KB: a voice call needs far less
        .agent_recv_timeout = 100,
        .data_ch_cfg = { .send_cache_size = 8 * 1024, .recv_cache_size = 16 * 1024 },
        .rtp_cfg = { .audio_recv_jitter = { .cache_size = 24 * 1024 }, .send_pool_size = 16 * 1024, .send_queue_num = 32 },
        .max_candidates = 4,
    };
    esp_peer_cfg_t cfg = {
        .role = ESP_PEER_ROLE_CONTROLLING,
        .audio_info = { .codec = ESP_PEER_AUDIO_CODEC_OPUS, .sample_rate = 48000, .channel = 2 },   // what WebRTC calls Opus, whatever is inside
        .audio_dir = ESP_PEER_MEDIA_DIR_SEND_RECV,
        .no_auto_reconnect = true,     // a dropped call ends: a new one is a new, paid session
        .enable_data_channel = true,   // OpenAI's calls have one; its events are read on the Mac, or here when the Mac is off
        .manual_ch_create = true,
        .extra_cfg = &more, .extra_size = sizeof(more),
        .on_state = on_state, .on_msg = on_msg, .on_audio_data = on_audio,
        .on_channel_open = on_channel_open, .on_channel_close = on_channel_close, .on_data = on_data,
    };
    if (esp_peer_open(&cfg, esp_peer_get_default_impl(), &s_peer) != ESP_PEER_ERR_NONE) {
        ESP_LOGW(TAG, "the connection didn't open");
        s_peer = NULL;
        goto bad;
    }
    atomic_store(&s_run, true);
    atomic_store(&s_tasks, 1);
    if (xTaskCreateWithCaps(rtc_task, "livertc", 24 * 1024, NULL, 7, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        atomic_store(&s_tasks, 0);
        goto bad;
    }
    atomic_fetch_add(&s_tasks, 1);
    if (xTaskCreateWithCaps(mic_task, "livemic", 40 * 1024, NULL, 6, &s_mic_th, MALLOC_CAP_SPIRAM) != pdPASS) {
        atomic_fetch_sub(&s_tasks, 1);
        goto bad;
    }
    if (esp_peer_new_connection(s_peer) == ESP_PEER_ERR_NONE) return true;
bad:
    live_rtc_close();
    return false;
}

const char *live_rtc_offer(int wait_ms)
{
    for (; wait_ms > 0 && !atomic_load(&s_offer_ready); wait_ms -= 10) vTaskDelay(pdMS_TO_TICKS(10));
    return atomic_load(&s_offer_ready) ? s_offer : NULL;
}

bool live_rtc_answer(const char *sdp)
{
    esp_peer_msg_t m = { .type = ESP_PEER_MSG_TYPE_SDP, .data = (uint8_t *)sdp, .size = strlen(sdp) };
    s_answer_ms = since_open();
    return esp_peer_send_msg(s_peer, &m) == ESP_PEER_ERR_NONE;
}

void live_rtc_mic(const int16_t *x, size_t n)
{
    live_ring_put(&s_mic, x, n);
    if (s_mic_th) xTaskNotifyGive(s_mic_th);
}

void live_rtc_close(void)
{
    atomic_store(&s_run, false);
    while (atomic_load(&s_tasks) > 0) vTaskDelay(pdMS_TO_TICKS(5));
    s_mic_th = NULL;
    atomic_store(&s_events_id, -1);
    if (s_peer) { esp_peer_close(s_peer); s_peer = NULL; }
    if (s_enc) { esp_opus_enc_close(s_enc); s_enc = NULL; }
    if (s_dec) { esp_opus_dec_close(s_dec); s_dec = NULL; }
    s_mic = (live_ring_t){ 0 };   // its buffer, s_pcm, s_in and s_offer are kept for the next call (live_rtc_open)
    heap_caps_free(s_packet);
    s_packet = NULL;
    int step = atomic_load(&s_step);
    if (s_answer_ms >= 0 && step < ESP_PEER_STATE_CONNECTED)   // answered and never up: where it stuck, ms from its opening
        use_log_keep("live link: stuck at %s; answer %d, pairing %d, paired %d, handshake %d, closed %d ms, %s",
                     live_link_stuck(step), s_answer_ms, s_step_ms[ESP_PEER_STATE_PAIRING], s_step_ms[ESP_PEER_STATE_PAIRED],
                     s_step_ms[ESP_PEER_STATE_CONNECTING], since_open(),
                     s_end_state < 0 ? "still trying" : s_end_state == ESP_PEER_STATE_CONNECT_FAILED ? "failed" : "dropped");
    ESP_LOGI(TAG, "closed: %lu packets sent, %lu played", (unsigned long)s_sent, (unsigned long)s_got);
    // battery.log too: did the mic's packets leave (sent / failed / before the link was up), did OpenAI's come back
    use_log_keep("live rtc: %lu packets sent, %lu send failed, %lu before connected; %lu in, %lu played, %lu bad; weakest %d dBm",
            (unsigned long)s_sent, (unsigned long)s_send_fail, (unsigned long)s_unsent, (unsigned long)s_rx,
            (unsigned long)s_got, (unsigned long)s_bad, sync_rssi_min());
}
#endif
