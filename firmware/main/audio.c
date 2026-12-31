// audio.c: Microphone capture, voice detection, and WAV recording to microSD.
// (the header, audio.h, describes how it is used)
#include "nvs.h"
#include "audio.h"
#include "click_curve.h"
#include "test.h"
#include "wake.h"
#include <math.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/message_buffer.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "use_log.h"
#include "note_buf_logic.h"
#include "mem_rescue.h"
#include "bigbuf.h"
#include "iram_logic.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_codec_dev.h"
#include "driver/i2s_common.h"   // the speaker queue's empty buffers, counted per chime (27 Dec)
#include "chime_gap_logic.h"
#include "driver/gpio.h"
#include "bsp/esp-bsp.h"
#include "app.h"
#include "pwrsleep.h"
#include "storage.h"
#include "wav.h"
#include "wallclock.h"
#if CONFIG_PUFFS_TALK_OVER || CONFIG_PUFFS_LIVE_VOICE
#include "esp_aec.h"
#include "aec_fifo.h"
#endif

#if CONFIG_PUFFS_TALK_OVER
#define TALK_OVER_ON 1   // talking over the answer: the mics listen while it speaks
#else
#define TALK_OVER_ON 0   // turn by turn (owner, 17 Dec 1:58 PM): the mics stay closed while it speaks
#endif
#if CONFIG_PUFFS_WAKE_WORD
#define MIC_ALWAYS 1   // the wake word listens all the time
#else
#define MIC_ALWAYS 0
#endif
#ifdef CONFIG_PUFFS_AEC_BARGE_DBFS
#define BARGE_DBFS CONFIG_PUFFS_AEC_BARGE_DBFS
#define BARGE_MS   CONFIG_PUFFS_AEC_BARGE_MS
#else   // (only talk-over uses them)
#define BARGE_DBFS 0
#define BARGE_MS   400
#endif
static const char *TAG = "audio";

#define SAMPLE_RATE     CONFIG_PUFFS_SAMPLE_RATE
#define FRAME_MS        20
#define FRAME_SAMPLES   (SAMPLE_RATE * FRAME_MS / 1000)
#define IN_CHANNELS     2          // ES7210 delivers MIC1 / MIC2 as L / R
#define PREROLL_SAMPLES (SAMPLE_RATE * CONFIG_PUFFS_PREROLL_MS / 1000)
// The stream buffer: 256 KB (~8 s of slack for slow SD writes) down to 64 KB (~2 s), taken per recording (note_buf_logic.h)
#define FILE_BUF_BYTES  (8 * 1024)    // stdio buffer: fewer, bigger SD writes (8 KB: internal RAM is for Wi-Fi)
#define MIN_FREE_AMBIENT (64ULL << 20)
#define MIN_FREE_NOTE    (8ULL << 20)
#define NOTE_SYNC_BYTES  (SAMPLE_RATE * 2 * 15)   // 15 s of sound
#ifdef CONFIG_PUFFS_SPEAKER
#define CONFIG_PUFFS_SPEAKER_OR_0 1
#else
#define CONFIG_PUFFS_SPEAKER_OR_0 0
#endif
#ifdef CONFIG_PUFFS_SPEAKER_VOLUME
#define CONFIG_PUFFS_SPEAKER_VOLUME_OR_70 CONFIG_PUFFS_SPEAKER_VOLUME
#else
#define CONFIG_PUFFS_SPEAKER_VOLUME_OR_70 70
#endif
#ifdef CONFIG_PUFFS_TALK_MAX_SEC
#define CONFIG_PUFFS_TALK_MAX_SEC_OR_30 CONFIG_PUFFS_TALK_MAX_SEC
#else
#define CONFIG_PUFFS_TALK_MAX_SEC_OR_30 30
#endif

#define SESS_NONE (-1)

// Everything goes to the writer through one message buffer, in order:
// OPEN, AUDIO, AUDIO, ..., CLOSE. Keeping control and audio in the same
// stream means a file can never get audio that belongs to the next one.
typedef enum { MSG_OPEN, MSG_AUDIO, MSG_CLOSE } msg_type_t;
typedef struct {
    uint8_t type;
    uint8_t kind;
    uint16_t len;     // payload bytes after this header
} msg_hdr_t;
#define MSG_MAX_PAYLOAD 4096

static esp_codec_dev_handle_t s_mic, s_spk;
// Taken by the capture task when a recording opens (under s_mb_lock), given back by the writer once a file is closed
// and nothing more is coming (27 Dec: 256 KB of PSRAM held from boot, idle but for a voice note). s_mb_claimed: a
// recording is using it (set under the lock at the open, cleared just before its CLOSE goes in), so the writer never
// frees it under a sender; the writer looks only after a CLOSE, and then only takes the lock (alloc-only hold).
static _Atomic(MessageBufferHandle_t) s_mb;
static atomic_bool s_mb_claimed;
static atomic_uint s_mb_kb;
static atomic_int  s_close_owed = SESS_NONE;   // a CLOSE that found no room (card stalled): sent as soon as it fits
static atomic_uint s_rec_dropped;              // bytes of this recording the full buffer turned away
static SemaphoreHandle_t s_mb_lock, s_mb_ready;
static StaticSemaphore_t s_mb_lock_mem, s_mb_ready_mem;

static int16_t *s_preroll;       // ring buffer, PSRAM
static size_t s_preroll_pos;
static size_t s_preroll_fill;

// Voice notes: what's asked of the capture task. A stop carries why (vn_end_t).
enum { NOTE_REQ_NONE, NOTE_REQ_START, NOTE_REQ_STOP };
static atomic_int  s_note_req;
static atomic_int  s_note_why;
static atomic_bool s_note_chat, s_note_paused, s_note_card_bad;
static atomic_uint s_note_pause_ms;
static atomic_uint s_note_lost;             // bytes of this note that never reached the card
static atomic_int  s_note_level;            // the loudest 0..100 since the screen last asked
static void (*s_note_done)(const vn_rec_t *);
static atomic_bool s_ambient_enabled;
static atomic_int  s_session = SESS_NONE;   // rec_kind_t or SESS_NONE
static atomic_uint s_session_ms;
static atomic_uint s_dropped;
static atomic_uint s_quiet_ms;
static atomic_bool s_near_reset;   // a new question: learn the talker's level afresh
static atomic_bool s_near_heard;   // this question: the mics have heard you (not just the Mac's words)
bool audio_ask_voice_heard(void) { return atomic_load(&s_near_heard); }
static volatile float s_level = -90, s_level_ch[2] = { -90, -90 };

#define PTT_MAX_SAMPLES (SAMPLE_RATE * CONFIG_PUFFS_TALK_MAX_SEC_OR_30)
#define PTT_SPARE   (96 * 1024)       // PSRAM left free after each piece
static ptt_rec_t *volatile s_ptt;     // the question, in pieces (ptt_rec.h)
static size_t s_ptt_free0, s_ptt_big0;   // PSRAM as it began
static bool s_ptt_logged;
static portMUX_TYPE s_ptt_mux = portMUX_INITIALIZER_UNLOCKED;
static atomic_bool s_ptt_on;
static atomic_int s_mic_holds;            // AUDIO_MIC_* bits
static volatile bool s_mic_is_open = true;   // opened at start, closed once nothing listens
static volatile int s_mic_open_ms;
static TaskHandle_t s_capture_th;
static esp_codec_dev_sample_info_t s_fs;
static void mic_poke(void) { if (s_capture_th) xTaskNotifyGive(s_capture_th); }
void audio_poke(void) { mic_poke(); }
void audio_mic_hold(int who, bool on)
{
    int old = on ? atomic_fetch_or(&s_mic_holds, who) : atomic_fetch_and(&s_mic_holds, ~who);
    if (on && !(old & who)) mic_poke();
}
bool audio_mic_on(void) { return s_mic_is_open; }

// The speaker's amplifier (GPIO 46): the codec powers it whenever the speaker is open, and muting
// alone leaves it drawing. Now it is cut after 5 s of quiet and powered again, with the DAC still
// muted, just before a sound (battery, 17 Dec 10:36 PM).
#define AMP_IO        BSP_POWER_AMP_IO
#define AMP_IDLE_US   5000000
#define AMP_SETTLE_MS 15
static volatile bool s_amp_on = true;
static volatile int64_t s_spk_used_us;
static portMUX_TYPE s_amp_mux = portMUX_INITIALIZER_UNLOCKED;
bool audio_amp_on(void) { return s_amp_on; }
// When it was last powered (ms since boot, one 32-bit word: read without a lock). Slow buzzes log it (26 Dec:
// taps of 400-610 ms with I2C failures, the amplifier waking suspected)
static volatile uint32_t s_amp_on_ms;
static inline void amp_on_mark(void) { s_amp_on_ms = (uint32_t)(esp_timer_get_time() / 1000); }
int audio_amp_on_ms_ago(void)
{
    if (!s_amp_on) return -1;
    return (int)((uint32_t)(esp_timer_get_time() / 1000) - s_amp_on_ms);
}
// The speaker's codec (ES8311) stays on with the amplifier off, playing silence. The green dot's naps close it
// (audio_rest, 21 Dec: 6 %/h overnight with the chip asleep 97% of the time); the next sound, or the mics opening
// (they share its clock), brings it back first, muted and at the volume it had.
static bool s_codec_on = true;
static SemaphoreHandle_t s_codec_mux;
static volatile int64_t s_codec_used_us;   // last asked for: audio_rest leaves it alone for 5 s after
static bool codec_wake(void)   // true if it was off
{
    bool woke = false;
    if (!s_spk || !s_codec_mux) return false;
    xSemaphoreTake(s_codec_mux, portMAX_DELAY);
    s_codec_used_us = esp_timer_get_time();
    if (!s_codec_on) {
        int64_t t0 = esp_timer_get_time();
        if (esp_codec_dev_open(s_spk, &s_fs) == ESP_CODEC_DEV_OK) {
            s_codec_on = woke = true;
            portENTER_CRITICAL(&s_amp_mux);
            s_amp_on = true;   // the codec's open powers the amplifier too: it goes off again after 5 s of quiet
            amp_on_mark();
            s_spk_used_us = esp_timer_get_time();
            portEXIT_CRITICAL(&s_amp_mux);
            ESP_LOGI(TAG, "speaker codec: on in %d ms", (int)((esp_timer_get_time() - t0) / 1000));
        } else ESP_LOGE(TAG, "speaker codec: could not reopen");
    }
    xSemaphoreGive(s_codec_mux);
    return woke;
}
static void spk_vol(int vol)   // a closed codec takes no volume: awake first
{
    codec_wake();
    esp_codec_dev_set_out_vol(s_spk, vol);
}
static void spk_mute(bool mute)
{
    bool woke = !mute && codec_wake();
    portENTER_CRITICAL(&s_amp_mux);
    s_spk_used_us = esp_timer_get_time();
    if (!mute && !s_amp_on) {
        gpio_set_level(AMP_IO, 1);
        s_amp_on = woke = true;
        amp_on_mark();
    }
    portEXIT_CRITICAL(&s_amp_mux);
    if (woke) vTaskDelay(pdMS_TO_TICKS(AMP_SETTLE_MS));   // powered up quiet, then the sound
    esp_codec_dev_set_out_mute(s_spk, mute);
}
// from the chime task when it's idle: off once nothing has played for 5 s
static void amp_maybe_off(bool keep)
{
    bool off = false;
    portENTER_CRITICAL(&s_amp_mux);
    if (s_amp_on && !keep && esp_timer_get_time() - s_spk_used_us > AMP_IDLE_US) {
        gpio_set_level(AMP_IO, 0);
        s_amp_on = false;
        off = true;
    }
    portEXIT_CRITICAL(&s_amp_mux);
    if (off) ESP_LOGI(TAG, "speaker amp: off (quiet 5 s)");
}
// Before a nap on the green dot. Only once the amplifier has gone off by itself (5 s of quiet), with the mics closed.
void audio_rest(void)
{
    if (!s_spk || !s_codec_mux || !s_codec_on || s_amp_on || s_mic_is_open) return;
    if (xSemaphoreTake(s_codec_mux, 0) != pdTRUE) return;   // waking up: not now
    if (s_codec_on && !s_amp_on && !s_mic_is_open && esp_timer_get_time() - s_codec_used_us > AMP_IDLE_US) {
        esp_codec_dev_close(s_spk);
        s_codec_on = false;
        ESP_LOGI(TAG, "speaker codec: off (green dot)");
    }
    xSemaphoreGive(s_codec_mux);
}
int audio_mic_open_ms(void) { return s_mic_open_ms; }
static atomic_bool s_ptt_preroll;   // start the next PTT buffer with the pre-roll (hands-free asks)
static atomic_int s_voice_run_ms;

// ---------------------------------------------------------------- public API

void audio_note_start(bool chat)
{
    atomic_store(&s_note_chat, chat);
    atomic_store(&s_note_req, NOTE_REQ_START);
    mic_poke();
}
void audio_note_stop(vn_end_t why)
{
    atomic_store(&s_note_why, why);
    atomic_store(&s_note_req, NOTE_REQ_STOP);
    mic_poke();
}
void audio_note_toggle(void) { if (audio_note_active()) audio_note_stop(VN_END_STOP); else audio_note_start(false); }
void audio_note_pause(bool on) { atomic_store(&s_note_paused, on); }
bool audio_note_paused(void) { return audio_note_active() && atomic_load(&s_note_paused); }
int audio_note_level(void) { return atomic_exchange(&s_note_level, 0); }
void audio_note_on_done(void (*cb)(const vn_rec_t *)) { s_note_done = cb; }
// Always-on listening is gone (owner, 17 Dec): without CONFIG_PUFFS_ALWAYS_ON nothing turns it on,
// so the mic opens only for a press, a tap or BOOT.
#ifdef CONFIG_PUFFS_ALWAYS_ON
#define AMBIENT_BUILT 1
#else
#define AMBIENT_BUILT 0
#endif
void audio_set_ambient(bool on) { atomic_store(&s_ambient_enabled, AMBIENT_BUILT && on); mic_poke(); }
bool audio_ambient_enabled(void) { return atomic_load(&s_ambient_enabled); }

// The owner's choice, kept in NVS: off until they turn it on.
void audio_set_ambient_saved(bool on)
{
    audio_set_ambient(on);
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) {
        nvs_set_u8(n, "rec", on);
        nvs_commit(n);
        nvs_close(n);
    }
    ESP_LOGI("audio", "recording %s (saved)", on ? "on" : "off");
}

// No "Read aloud" setting (owner, 15 Dec 5:59 PM): answers are always spoken, Silent is the one
// mute. An old saved aloud=0 in NVS is no longer read, so it can't keep answers quiet.

static int s_vol = -1;   // speaker volume 10-100, -1: not read from NVS yet
// Never fully silent (owner, 10 Dec: the slider at 0 muted every answer);
// Incognito is the only mute. A saved value under this is raised on boot.
#define VOL_MIN 10
int audio_volume(void)
{
    if (s_vol < 0) {
        uint8_t v = 100;   // loud by default: kids listen from across the room (owner, 9 Dec)
        nvs_handle_t n;
        if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "vol", &v); nvs_close(n); }
        s_vol = v > 100 ? 100 : v < VOL_MIN ? VOL_MIN : v;
        if (v < VOL_MIN) ESP_LOGI("audio", "saved volume %u%% raised to %d%% (never silent)", v, VOL_MIN);
    }
    return s_vol;
}
void audio_set_volume(int pct, bool save)
{
    s_vol = pct < VOL_MIN ? VOL_MIN : pct > 100 ? 100 : pct;
    if (!save) return;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) { nvs_set_u8(n, "vol", (uint8_t)s_vol); nvs_commit(n); nvs_close(n); }
    ESP_LOGI("audio", "volume %d%% (saved)", s_vol);
}

static bool s_boost;   // Settings > Sound > Boost
static void boost_load(void)
{
    uint8_t on = 0;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "boost", &on); nvs_close(n); }
    s_boost = on;
}

bool audio_ambient_saved(void)
{
    uint8_t on = 0;   // off by default
    nvs_handle_t n;
    if (!AMBIENT_BUILT) {   // an old "on" from before it was removed: cleared, never used
        if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) {
            if (nvs_erase_key(n, "rec") == ESP_OK) { nvs_commit(n); ESP_LOGI("audio", "old always-on choice cleared"); }
            nvs_close(n);
        }
        return false;
    }
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "rec", &on); nvs_close(n); }
    return on;
}
bool audio_note_active(void) { return atomic_load(&s_session) == REC_NOTE; }
bool audio_ambient_active(void) { return atomic_load(&s_session) == REC_AMBIENT; }
uint32_t audio_session_ms(void) { return atomic_load(&s_session_ms); }
uint32_t audio_quiet_ms(void) { return atomic_load(&s_quiet_ms); }
float audio_level_dbfs(void) { return s_level; }
float audio_level_ch_dbfs(int ch) { return (ch == 0 || ch == 1) ? s_level_ch[ch] : -90; }
uint32_t audio_dropped_bytes(void) { return atomic_load(&s_dropped); }

esp_err_t audio_init(void)
{
    // The question is recorded in pieces taken as you talk and given back after it's sent (ptt_rec.h; held
    // from boot it kept ~1.9 MB of PSRAM, and Music opening by itself left 15 KB: 13 Dec).
#if CONFIG_PUFFS_SPEAKER
    s_spk = bsp_audio_codec_speaker_init();
#else
    s_spk = NULL;   // speaker off (CONFIG_PUFFS_SPEAKER): mics only
#endif
    boost_load();
    s_mic = bsp_audio_codec_microphone_init();
    if (!s_mic) {
        ESP_LOGE(TAG, "ES7210 microphone codec init failed");
        return ESP_FAIL;
    }
    esp_codec_dev_sample_info_t fs = {
        .sample_rate = SAMPLE_RATE,
        .channel = IN_CHANNELS,
        .bits_per_sample = 16,
    };
    s_fs = fs;   // the mics and the speaker reopen with it
    s_codec_mux = xSemaphoreCreateMutex();
    // Same order as Waveshare's spectrum-analyzer demo: speaker, then mic.
    if (s_spk && esp_codec_dev_open(s_spk, &fs) == ESP_CODEC_DEV_OK) {
        esp_codec_dev_set_out_vol(s_spk, 60);
        esp_codec_dev_set_out_mute(s_spk, true);
        s_spk_used_us = esp_timer_get_time();
    } else if (CONFIG_PUFFS_SPEAKER_OR_0) {
        ESP_LOGW(TAG, "speaker codec not available; beeps disabled");
        s_spk = NULL;
    } else {
        s_spk = NULL;
    }
    if (esp_codec_dev_open(s_mic, &fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "could not open microphone");
        return ESP_FAIL;
    }
    esp_codec_dev_set_in_gain(s_mic, CONFIG_PUFFS_MIC_GAIN_DB);
    ESP_LOGI(TAG, "mics open: %d Hz, %d ch, gain %d dB", SAMPLE_RATE, IN_CHANNELS, CONFIG_PUFFS_MIC_GAIN_DB);
    if (s_spk) audio_chime_warm();
    return ESP_OK;
}

void audio_ptt_begin_preroll(void)
{
    atomic_store(&s_ptt_preroll, true);
    audio_ptt_begin();
}
int audio_voice_run_ms(void) { return atomic_load(&s_voice_run_ms); }

// Pieces of a question come from PSRAM as you talk, as long as this much stays free for everything else
static void *ptt_piece(size_t bytes)
{
    return heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >= bytes + PTT_SPARE ? heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM) : NULL;
}
static void ptt_drop(ptt_rec_t *r)
{
    if (!r) return;
    ptt_rec_drop(r, heap_caps_free);
    heap_caps_free(r);
}
void audio_ptt_begin(void)
{
    s_ptt_free0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    s_ptt_big0 = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    if (!s_ptt) {
        ptt_rec_t *r = heap_caps_calloc(1, sizeof(*r), MALLOC_CAP_SPIRAM);
        if (r) ptt_rec_reset(r, PTT_MAX_SAMPLES);
        if (r && !ptt_rec_room(r, ptt_piece)) { ptt_drop(r); r = NULL; }
        portENTER_CRITICAL(&s_ptt_mux);
        s_ptt = r;
        portEXIT_CRITICAL(&s_ptt_mux);
        if (!r) use_log("ask: no room to record (PSRAM %u KB free, largest %u KB)", (unsigned)(s_ptt_free0 / 1024), (unsigned)(s_ptt_big0 / 1024));
    } else ptt_rec_reset(s_ptt, PTT_MAX_SAMPLES);
    s_ptt_logged = false;
    atomic_store(&s_near_reset, true);
    atomic_store(&s_ptt_on, s_ptt != NULL);
    mic_poke();
}

bool audio_ptt_ok(void) { return s_ptt != NULL; }

static atomic_bool s_ptt_keep;   // audio_ptt_take is at work: an earlier ask ending leaves the buffer alone
void audio_ptt_release(void)   // the question is sent (or dropped): its buffer goes back
{
    if (atomic_load(&s_ptt_keep)) return;
    ptt_rec_t *drop = NULL;
    portENTER_CRITICAL(&s_ptt_mux);
    if (!atomic_load(&s_ptt_on)) { drop = s_ptt; s_ptt = NULL; }
    portEXIT_CRITICAL(&s_ptt_mux);
    ptt_drop(drop);
}

const ptt_rec_t *audio_ptt_peek(size_t *samples)
{
    const ptt_rec_t *r = s_ptt;
    *samples = r ? atomic_load(&r->n) : 0;
    return r;
}

void audio_ptt_end(size_t *samples)
{
    atomic_store(&s_ptt_on, false);
    vTaskDelay(pdMS_TO_TICKS(FRAME_MS * 2));   // let the last frame land
    portENTER_CRITICAL(&s_ptt_mux);   // (an ask that failed can give it back meanwhile: talk.c)
    bool there = s_ptt != NULL, full = there && s_ptt->full;
    *samples = there ? atomic_load(&s_ptt->n) : 0;
    portEXIT_CRITICAL(&s_ptt_mux);
    if (!there || s_ptt_logged) return;
    s_ptt_logged = true;   // once a question: how long, and what PSRAM had before it and has now
    use_log("ask: %u.%u s recorded%s, PSRAM %u KB free, largest %u; at the start %u, %u", (unsigned)(*samples / SAMPLE_RATE),
            (unsigned)(*samples * 10 / SAMPLE_RATE % 10), full ? ", CUT SHORT: no room" : "",
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(s_ptt_free0 / 1024), (unsigned)(s_ptt_big0 / 1024));
}

// The recording ends and changes hands as it is (no copy)
ptt_rec_t *audio_ptt_take(size_t *samples)
{
    atomic_store(&s_ptt_keep, true);
    audio_ptt_end(samples);
    portENTER_CRITICAL(&s_ptt_mux);
    ptt_rec_t *r = s_ptt;
    s_ptt = NULL;
    portEXIT_CRITICAL(&s_ptt_mux);
    atomic_store(&s_ptt_keep, false);
    if (!*samples) { ptt_drop(r); r = NULL; }
    return r;
}
void audio_ptt_drop(ptt_rec_t *r) { ptt_drop(r); }

// Incognito (owner, 10 Dec): no sound at all, the speaker stays muted; replies
// come as text only. Saved in NVS ("incog").
static int8_t s_incog = -1;
bool audio_incognito(void)
{
    if (s_incog < 0) {
        uint8_t on = 0;
        nvs_handle_t n;
        if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "incog", &on); nvs_close(n); }
        s_incog = on ? 1 : 0;
    }
    return s_incog == 1;
}
void audio_set_incognito(bool on)
{
    s_incog = on;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) { nvs_set_u8(n, "incog", on); nvs_commit(n); nvs_close(n); }
    if (on && s_spk) spk_mute(true);
    ESP_LOGI("audio", "incognito %s (saved)", on ? "on: no sound" : "off");
}


#if CONFIG_PUFFS_TALK_OVER || CONFIG_PUFFS_LIVE_VOICE
// Talk over the answer (owner, 16 Dec; Meta's gadget SDK has it as software AEC): while the voice
// plays, the mics go through ESP-SR's full-duplex echo canceller with what we sent to the speaker
// as its reference, so the voice detector hears you and not the answer. Speaking over the answer
// for a moment interrupts it, like a BOOT press, and what you said becomes the next question.
// The reference is a FIFO filled by audio_play() and read 20 ms at a time by the capture task,
// CONFIG_PUFFS_AEC_DELAY_MS behind (the speaker's DMA queue plus the mic's). The canceller lives
// in PSRAM (no internal RAM) and only while the voice plays.
#define REF_CAP     (SAMPLE_RATE)            // 1 s of reference
#define AEC_DELAY   (SAMPLE_RATE * CONFIG_PUFFS_AEC_DELAY_MS / 1000)
static int16_t *s_ref;                       // PSRAM ring
static atomic_uint s_ref_w;                  // samples ever written (the ring index is mod REF_CAP)
static atomic_bool s_ref_new;                // a new answer started: realign
static aec_handle_t *s_aec;
static int s_aec_chunk;
static int16_t *s_aec_in, *s_aec_rf, *s_aec_out, *s_clean;   // chunk accumulators and the cleaned FIFO
static int s_acc_n, s_clean_n;
static uint32_t s_ref_r;

// Live voice (live.c): a call where both sides may talk at once. The mics stay open and every 20 ms
// frame, with the speaker's sound taken out, goes to the call. The call plays all the time, silence
// too, so what the canceller compares against keeps step with the speaker.
static atomic_bool s_live;
static void (*volatile s_live_mic)(const int16_t *mono, size_t n);

static void ref_push(const int16_t *x, size_t n)   // audio_play: what the speaker is about to say
{
    if (!s_ref) return;
    uint32_t w = atomic_load(&s_ref_w);
    for (size_t i = 0; i < n; i++) s_ref[(w + i) % REF_CAP] = x[i];
    atomic_store(&s_ref_w, w + n);
}

static bool aec_open(void)
{
    if (s_aec) return true;
    if (!s_ref) s_ref = heap_caps_calloc(REF_CAP, sizeof(int16_t), MALLOC_CAP_SPIRAM);
    aec_config_t c = { .mic_num = 1, .ref_num = 1, .out_num = 1, .filter_length = 4, .sample_rate = SAMPLE_RATE,
                       .caps = MALLOC_CAP_SPIRAM, .mode = AEC_MODE_FD_LOW_COST, .nlp_level = AEC_NLP_LEVEL_AGGR };
    if (s_ref) s_aec = aec_create_from_config(&c);
    if (!s_aec) { ESP_LOGW(TAG, "echo canceller didn't start: the mics stay deaf while it talks"); return false; }
    s_aec_chunk = aec_get_chunksize(s_aec);
    size_t b = (size_t)s_aec_chunk * sizeof(int16_t);
    s_aec_in = heap_caps_aligned_alloc(16, b, MALLOC_CAP_SPIRAM);
    s_aec_rf = heap_caps_aligned_alloc(16, b, MALLOC_CAP_SPIRAM);
    s_aec_out = heap_caps_aligned_alloc(16, b, MALLOC_CAP_SPIRAM);
    s_clean = heap_caps_malloc(aec_fifo_cap(s_aec_chunk, FRAME_SAMPLES) * sizeof(int16_t), MALLOC_CAP_SPIRAM);   // was one chunk + one frame: overrun (aec_fifo.h)
    if (!s_aec_in || !s_aec_rf || !s_aec_out || !s_clean) {
        aec_destroy(s_aec); s_aec = NULL;
        heap_caps_free(s_aec_in); heap_caps_free(s_aec_rf); heap_caps_free(s_aec_out); heap_caps_free(s_clean);
        s_aec_in = s_aec_rf = s_aec_out = s_clean = NULL;
        return false;
    }
    s_acc_n = s_clean_n = 0;
    return true;
}

static void aec_close(void)
{
    if (!s_aec) return;
    aec_destroy(s_aec);
    s_aec = NULL;
    heap_caps_free(s_aec_in); heap_caps_free(s_aec_rf); heap_caps_free(s_aec_out); heap_caps_free(s_clean);
    s_aec_in = s_aec_rf = s_aec_out = s_clean = NULL;
}

// One 20 ms mic frame in, the same frame with the answer's echo taken out (a chunk late at most;
// silence until the first chunk is through).
static void aec_frame(int16_t *mono)
{
    uint32_t w = atomic_load(&s_ref_w);
    if (atomic_exchange(&s_ref_new, false) || (int32_t)(w - s_ref_r) > REF_CAP - FRAME_SAMPLES ||
        (int32_t)(w - s_ref_r) < 0)
        s_ref_r = w - AEC_DELAY;   // realign: AEC_DELAY behind what's been written
    for (int i = 0; i < FRAME_SAMPLES; i++) {
        uint32_t k = s_ref_r + i;
        s_aec_in[s_acc_n] = mono[i];
        s_aec_rf[s_acc_n] = (int32_t)(w - k) > 0 && (int32_t)(w - k) <= REF_CAP ? s_ref[k % REF_CAP] : 0;
        if (++s_acc_n == s_aec_chunk) {
            aec_process(s_aec, s_aec_in, s_aec_rf, s_aec_out);
            s_clean_n = aec_fifo_push(s_clean, aec_fifo_cap(s_aec_chunk, FRAME_SAMPLES), s_clean_n, s_aec_out, s_aec_chunk);
            s_acc_n = 0;
        }
    }
    s_ref_r += FRAME_SAMPLES;
    if (s_clean_n >= FRAME_SAMPLES) {
        memcpy(mono, s_clean, FRAME_SAMPLES * sizeof(int16_t));
        s_clean_n -= FRAME_SAMPLES;
        memmove(s_clean, s_clean + FRAME_SAMPLES, s_clean_n * sizeof(int16_t));
    } else {
        memset(mono, 0, FRAME_SAMPLES * sizeof(int16_t));
    }
}
#endif
static bool live_on(void)
{
#if CONFIG_PUFFS_LIVE_VOICE
    return atomic_load(&s_live);
#else
    return false;
#endif
}
static volatile bool s_spk_held;   // audio_speaker_on(true): the voice owns the speaker
static volatile int64_t s_spk_off_us;   // when the voice let the speaker go
// Turn by turn (owner, 17 Dec 1:58 PM / 2:06 PM: it heard its own reply): the follow-up mic opens
// only once the voice has let the speaker go and its last samples have left it
bool audio_speaker_quiet(int tail_ms)
{
    return !s_spk_held && esp_timer_get_time() - s_spk_off_us >= (int64_t)tail_ms * 1000;
}
// The voice starts writing after a wait (a chime had the speaker): the canceller lines up with it afresh
void audio_ref_realign(void)
{
#if CONFIG_PUFFS_TALK_OVER || CONFIG_PUFFS_LIVE_VOICE
    atomic_store(&s_ref_new, true);
#endif
}
static volatile bool s_spk_sample;   // the held speaker is a Settings voice sample: no echo canceller
void audio_speaker_on(bool on)
{
    if (!s_spk) return;
    if (on && audio_incognito()) return;   // stays muted
    if (on) spk_vol(audio_volume());
#if CONFIG_PUFFS_TALK_OVER || CONFIG_PUFFS_LIVE_VOICE
    if (on && !s_spk_held) atomic_store(&s_ref_new, true);
#endif
    if (s_spk_held && !on) s_spk_off_us = esp_timer_get_time();
    s_spk_held = on;
    if (on && TALK_OVER_ON) mic_poke();   // talk-over listens while it speaks
    if (!on) s_spk_sample = false;
    spk_mute(!on);
}
// The level changed while the voice holds the speaker (Messages' buttons, hw_volume.c): the codec takes it now,
// not at the next answer. A live call's sound and an answer both play through audio_play, so both follow. Idle, the
// next sound sets it as ever (audio_speaker_on, the chime task); a closed codec is left closed.
void audio_volume_apply(void)
{
    if (!s_spk || !s_codec_mux || audio_incognito()) return;
    xSemaphoreTake(s_codec_mux, portMAX_DELAY);
    if (s_codec_on && s_spk_held) esp_codec_dev_set_out_vol(s_spk, audio_volume());
    xSemaphoreGive(s_codec_mux);
}
#if CONFIG_PUFFS_LIVE_VOICE
void audio_live(void (*mic)(const int16_t *mono, size_t n))
{
    if (mic) {
        s_live_mic = mic;
        atomic_store(&s_live, true);
        mic_poke();
        audio_speaker_on(true);
    } else {
        atomic_store(&s_live, false);   // the capture task gives the canceller's memory back on its next frame
        s_live_mic = NULL;
        audio_speaker_on(false);
    }
}
#endif
// A voice sample in Settings (17 Dec, owner: Settings went janky while one played): the speaker
// held like an answer, but no echo canceller, since there is nothing to talk over
void audio_speaker_sample(bool on)
{
    audio_speaker_on(on);
    s_spk_sample = on && s_spk_held;
}

// The Mac's voice comes in quiet: double it. Boost (Settings) goes to 3x with a
// soft knee above ~70% so peaks round off instead of crackling.
bool audio_boost(void) { return s_boost; }
void audio_set_boost(bool on)
{
    s_boost = on;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) { nvs_set_u8(n, "boost", on); nvs_commit(n); nvs_close(n); }
    ESP_LOGI("audio", "volume boost %s (saved)", on ? "on" : "off");
}
static inline int16_t voice_gain(int16_t s)
{
    float x = s * (s_boost ? 3.0f : 2.0f) / 32768.0f;
    const float knee = 0.7f;
    float a = fabsf(x);
    if (a > knee) a = knee + (1 - knee) * tanhf((a - knee) / (1 - knee));
    float y = x < 0 ? -a : a;
    return (int16_t)(y * 32767);
}

#if CONFIG_PUFFS_TEST_HOOKS
// As it comes, no voice gain: the test sweep that measures the speaker
void audio_play_raw(const int16_t *samples, size_t n)
{
    if (!s_spk) return;
    static int16_t st[512 * 2];
    while (n) {
        size_t k = n > 512 ? 512 : n;
        for (size_t i = 0; i < k; i++) st[2 * i] = st[2 * i + 1] = samples[i];
        esp_codec_dev_write(s_spk, st, k * 2 * sizeof(int16_t));
        samples += k;
        n -= k;
    }
}
#endif

// Loudness compensation keyed to the volume (owner, 10 Dec; as phones do):
// quiet, the ear loses the low end first, so the lowest band this speaker
// really plays (~1 kHz; measured 10 Dec, nothing much below 800 Hz) gets up
// to +6 dB at 10% volume, tapering to none at 70% and up, where more would
// only push the little driver into distortion. The whole voice comes down by
// half the boost so the peaks keep their headroom under the soft knee.
static float s_lc_b[3], s_lc_a[2], s_lc_x[2], s_lc_y[2], s_lc_pre = 1.0f;
static int s_lc_vol = -1;
static void loudness_setup(int vol)
{
    float db = vol >= 70 ? 0.0f : 6.0f * (70 - vol) / 60.0f;
    if (db > 6.0f) db = 6.0f;
    float A = powf(10.0f, db / 40.0f), w = 2 * (float)M_PI * 1000.0f / SAMPLE_RATE, al = sinf(w) / (2 * 0.9f);
    float a0 = 1 + al / A;
    s_lc_b[0] = (1 + al * A) / a0; s_lc_b[1] = -2 * cosf(w) / a0; s_lc_b[2] = (1 - al * A) / a0;
    s_lc_a[0] = -2 * cosf(w) / a0; s_lc_a[1] = (1 - al / A) / a0;
    s_lc_pre = powf(10.0f, -db / 40.0f);
    s_lc_vol = vol;
    ESP_LOGI(TAG, "loudness: +%.1f dB at 1 kHz for volume %d%%", db, vol);
}
static inline int16_t loudness(int16_t s)
{
    float x = s * s_lc_pre;
    float y = s_lc_b[0] * x + s_lc_b[1] * s_lc_x[0] + s_lc_b[2] * s_lc_x[1] - s_lc_a[0] * s_lc_y[0] - s_lc_a[1] * s_lc_y[1];
    s_lc_x[1] = s_lc_x[0]; s_lc_x[0] = x;
    s_lc_y[1] = s_lc_y[0]; s_lc_y[0] = y;
    if (y > 32767) y = 32767; else if (y < -32768) y = -32768;
    return (int16_t)y;
}

void audio_play(const int16_t *samples, size_t n)
{
    if (!s_spk || audio_incognito()) return;
    if (audio_volume() != s_lc_vol) loudness_setup(audio_volume());
    // The codec runs 2-channel; duplicate mono into both. PSRAM (3 KB with m below, 22 Dec): the I2S driver copies
    // them into its own DMA buffers, so they needn't be internal
    static EXT_RAM_BSS_ATTR int16_t st[512 * 2];
    while (n) {
        size_t k = n > 512 ? 512 : n;
        for (size_t i = 0; i < k; i++) st[2 * i] = st[2 * i + 1] = voice_gain(loudness(samples[i]));
#if CONFIG_PUFFS_TALK_OVER || CONFIG_PUFFS_LIVE_VOICE
        {
            static EXT_RAM_BSS_ATTR int16_t m[512];   // one caller (the reply's voice), off its stack
            for (size_t i = 0; i < k; i++) m[i] = st[2 * i];
            ref_push(m, k);
        }
#endif
        esp_codec_dev_write(s_spk, st, k * 2 * sizeof(int16_t));
        samples += k;
        n -= k;
    }
}

// Start and end chimes (owner, 10 Dec: the two-note beep grated): a kalimba
// arpeggio, C5 E5 G5 up to start and down to end, 80 ms apart, each note a
// sine plus a soft third harmonic with a 3 ms attack and a 0.28 s decay. The
// backup (CONFIG_PUFFS_CHIME_BUBBLE) is a 0.16 s bubble glide. Made and played
// by a small task, so the screen never waits on the ~1.4 s of sound.
// Every chime and the error cue 4 dB down (owner, 13 Dec 6:48 PM: "the chime ... lower that a little
// bit so it's in line with the speaking voice"). Measured through the keychain's own gain (voice x2
// with its soft knee): Chatterbox replies -19 to -22.5 dBFS RMS, the Kalimba chime -17 (-14.7 for
// the louder "your turn" one); a held tone reads louder than speech at the same RMS, so -4 dB puts
// the Kalimba at -21, in the voice's range. The volume setting and its 10% floor are unchanged.
#define CHIME_TRIM 0.631f   // -4 dB
static QueueHandle_t s_chime_q;
static volatile int64_t s_chime_quiet_at;

static int chime_render(bool rising, float gain, int16_t **out, int style)
{
    const int lead = SAMPLE_RATE * 60 / 1000;   // quiet while the amplifier wakes
    float *m;
    int n;
    if (style == 4 || style == 5) {   // Marimba (two notes) or Glass bell (one long strike): struck partials
    // {Hz, level, decay s} per partial; the marimba's second note 150 ms on
    static const float mar[3][2] = { { 1.0f, 0.0f }, { 4.0f, 0.251f }, { 10.0f, 0.056f } };   // x f0: 0, -12, -25 dB
    const float glass_up[3][2] = { { 1320.0f, 1.0f }, { 3640.0f, 0.316f }, { 7120.0f, 0.112f } };
    const float glass_dn[3][2] = { { 880.0f, 1.0f }, { 2430.0f, 0.282f }, { 4750.0f, 0.089f } };
    const bool bell = style == 5;
    const int step = SAMPLE_RATE * 150 / 1000, len = SAMPLE_RATE * (bell ? 1300 : 700) / 1000;
    n = lead + (bell ? 0 : step) + len;
    m = heap_caps_calloc(n, sizeof(float), MALLOC_CAP_SPIRAM);
    if (!m) return 0;
    const int notes = bell ? 1 : 2;
    for (int k = 0; k < notes; k++) {
        float f0 = rising ? (k ? 1046.5f : 784.0f) : (k ? 784.0f : 1046.5f);
        int o = lead + k * step;
        for (int i = 0; i < len; i++) {
            float t = (float)i / SAMPLE_RATE, v = 0;
            float att = fminf(1.0f, t / 0.002f);
            for (int q = 0; q < 3; q++) {
                float hz = bell ? (rising ? glass_up : glass_dn)[q][0] : f0 * mar[q][0];
                float a = bell ? (rising ? glass_up : glass_dn)[q][1] : mar[q][1];
                float dec = (bell ? 0.35f : 0.17f) / (1.0f + q);   // higher partials die sooner (about 1 s and 0.5 s to quiet)
                if (hz < SAMPLE_RATE / 2) v += a * sinf(2 * (float)M_PI * hz * t) * expf(-t / dec);
            }
            if (i > len - SAMPLE_RATE / 50) v *= (float)(len - i) / (SAMPLE_RATE / 50);
            m[o + i] += v * att;
        }
    }
    } else if (style == 6) {   // Breath: a soft swell of noise (700-1500 Hz on this speaker) over a faint sine
    const int body = SAMPLE_RATE * 400 / 1000;
    n = lead + body + SAMPLE_RATE * 60 / 1000;
    m = heap_caps_calloc(n, sizeof(float), MALLOC_CAP_SPIRAM);
    if (!m) return 0;
    uint32_t seed = 12345;
    float lp1 = 0, lp2 = 0, hp_prev_in = 0, hp = 0;
    const float a_lp = 1.0f - expf(-2 * (float)M_PI * 1500.0f / SAMPLE_RATE);
    const float a_hp = expf(-2 * (float)M_PI * 700.0f / SAMPLE_RATE);
    const float fs = rising ? 660.0f : 440.0f;
    for (int i = 0; i < body; i++) {
        float t = (float)i / SAMPLE_RATE;
        seed = seed * 1664525u + 1013904223u;
        float w = ((seed >> 8) / 8388608.0f) - 1.0f;
        lp1 += a_lp * (w - lp1);
        lp2 += a_lp * (lp1 - lp2);            // two poles: low-passed at 1.5 kHz
        hp = a_hp * (hp + lp2 - hp_prev_in);  // then high-passed at 700 Hz
        hp_prev_in = lp2;
        float env = t < 0.2f ? t / 0.2f : t > 0.25f ? fmaxf(0.0f, 1.0f - (t - 0.25f) / 0.15f) : 1.0f;
        env = env * env * (3 - 2 * env);      // smooth
        m[lead + i] = (hp * 4.0f + 0.25f * sinf(2 * (float)M_PI * fs * t)) * env;
    }
    } else if (style == 2) {   // Beep (classic): two soft notes a fifth apart, A5 and E6, 85 ms each (the first chime, 8 Dec)
    const int note = SAMPLE_RATE * 85 / 1000, gap = SAMPLE_RATE * 30 / 1000;
    n = lead + 2 * note + gap + SAMPLE_RATE * 150 / 1000;
    m = heap_caps_calloc(n, sizeof(float), MALLOC_CAP_SPIRAM);
    if (!m) return 0;
    const float f[2] = { rising ? 880.0f : 1318.5f, rising ? 1318.5f : 880.0f };
    for (int k = 0; k < 2; k++) {
        int o = lead + k * (note + gap);
        for (int i = 0; i < note; i++) {
            float t = (float)i / SAMPLE_RATE;
            float env = fminf(1.0f, i / (SAMPLE_RATE * 0.006f)) * expf(-t * 18.0f);
            m[o + i] = (sinf(2 * (float)M_PI * f[k] * t) + 0.25f * sinf(4 * (float)M_PI * f[k] * t)) * env;
        }
    }
    } else if (style == 1 || style == 3) {   // Bubble: 3 as it was, 1 the same only louder
    // the original Bubble (owner, 11 Dec: the reworked higher one sounded wrong):
    // the same pure 0.16 s 500-900 Hz glide, only louder (peak 0.92, was 0.6).
    // No round-off: its overtones land at 1.5-2.7 kHz, where this speaker is
    // 30-40 dB louder than at 500-900 Hz, so they drowned the bubble and it
    // sounded like a different, higher chime (owner, 11 Dec: "still the weird chime")
    const float dur = 0.16f, f0 = rising ? 500.0f : 800.0f, f1 = rising ? 900.0f : 450.0f;
    const int body = (int)(SAMPLE_RATE * dur);
    n = lead + body + SAMPLE_RATE * 80 / 1000;
    m = heap_caps_calloc(n, sizeof(float), MALLOC_CAP_SPIRAM);
    if (!m) return 0;
    float ph = 0;
    for (int i = 0; i < body; i++) {
        float u = (float)i / body;
        float f = f0 * powf(f1 / f0, u);   // a geometric glide
        ph += 2 * (float)M_PI * f / SAMPLE_RATE;
        m[lead + i] = sinf(ph) * powf(sinf((float)M_PI * u), 1.5f);
    }
    } else {   // Kalimba (the default)
    static const float hz[3] = { 523.25f, 659.26f, 783.99f };   // MIDI 72, 76, 79
    // 0.7 s rings (were 1.2 s, 10 Dec): the same three notes, done in under a second
    const int step = SAMPLE_RATE * 80 / 1000, len = SAMPLE_RATE * 700 / 1000, fade = SAMPLE_RATE * 40 / 1000;
    n = lead + 2 * step + len;
    m = heap_caps_calloc(n, sizeof(float), MALLOC_CAP_SPIRAM);
    if (!m) return 0;
    for (int k = 0; k < 3; k++) {
        float f = hz[rising ? k : 2 - k];
        int o = lead + k * step;
        for (int i = 0; i < len; i++) {
            float t = (float)i / SAMPLE_RATE;
            float env = fminf(1.0f, t / 0.003f) * expf(-t / 0.2f);
            if (i > len - fade) env *= (float)(len - i) / fade;
            m[o + i] += (sinf(2 * (float)M_PI * f * t) + 0.15f * sinf(6 * (float)M_PI * f * t)) * env;
        }
    }
    }
    float peak = 1e-6f;
    for (int i = 0; i < n; i++) peak = fmaxf(peak, fabsf(m[i]));
    int16_t *buf = heap_caps_malloc(n * sizeof(int16_t), MALLOC_CAP_SPIRAM);   // one channel: doubled as it plays (chime_play)
    if (!buf) { free(m); return 0; }
    // the peak at 0.6 of full scale (more for the "your turn" one). Bubble at
    // 0.92: measured with the keychain's own mics (10 Dec) it was 16 dB under
    // Kalimba at 0.6; 0.92 gives it +3.7 dB, the same pure sound. It can't
    // match Kalimba: this speaker is 30-40 dB quieter at 500-900 Hz than at 2 kHz
    // Beep at 0.6 too: it sits at 880-1320 Hz, where this speaker is already loud
    // Breath at 0.85: noise has a low peak-to-loudness, and it sits low on this speaker
    float k = fminf(0.92f, (style == 1 ? 0.92f : style == 6 ? 0.85f : 0.6f) * gain) * CHIME_TRIM * 32767 / peak;
    for (int i = 0; i < n; i++) {
        float x = m[i] * k;
        if (x > 30000) x = 30000; else if (x < -30000) x = -30000;
        buf[i] = (int16_t)x;
    }
    free(m);
    *out = buf;
    return n;
}

// The "that didn't work" cue (owner, 10 Dec: a failed ask had no sound, and
// nothing to read when you aren't looking): two soft kalimba notes falling a
// minor third, G4 then E4, 140 ms apart, a little quieter than the chimes.
static int error_render(int16_t **out)
{
    const int lead = SAMPLE_RATE * 60 / 1000, step = SAMPLE_RATE * 140 / 1000;
    const int len = SAMPLE_RATE * 500 / 1000, fade = SAMPLE_RATE * 40 / 1000, n = lead + step + len;
    static const float hz[2] = { 392.00f, 329.63f };
    float *m = heap_caps_calloc(n, sizeof(float), MALLOC_CAP_SPIRAM);
    int16_t *buf = heap_caps_malloc(n * sizeof(int16_t), MALLOC_CAP_SPIRAM);   // one channel (chime_play)
    if (!m || !buf) { heap_caps_free(m); heap_caps_free(buf); return 0; }
    for (int k = 0; k < 2; k++) {
        for (int i = 0; i < len; i++) {
            float t = (float)i / SAMPLE_RATE;
            float env = fminf(1.0f, t / 0.004f) * expf(-t / 0.16f);
            if (i > len - fade) env *= (float)(len - i) / fade;
            m[lead + k * step + i] += (sinf(2 * (float)M_PI * hz[k] * t) + 0.12f * sinf(6 * (float)M_PI * hz[k] * t)) * env;
        }
    }
    float peak = 1e-6f;
    for (int i = 0; i < n; i++) peak = fmaxf(peak, fabsf(m[i]));
    float g = 0.45f * CHIME_TRIM * 32767 / peak;
    for (int i = 0; i < n; i++) buf[i] = (int16_t)(m[i] * g);
    heap_caps_free(m);
    *out = buf;
    return n;
}

// all four chimes (start/end, normal/loud) and the error cue made once, at
// boot: a press plays at once instead of after the sound is worked out (10 Dec)
static int16_t *s_chime_buf[7];   // one channel each (13 Dec: left and right were the same samples, kept twice)
static int s_chime_n[7];
#define CHIME_CLICK 5   // the Click buzz's tick (owner, 16 Dec 7:09 PM)
#define CHIME_TAP   6   // the same, half as loud: every control tap (owner, 16 Dec 8:09 PM, back 9:03 PM)
#define IS_TICK(v)  ((v) == CHIME_CLICK || (v) == CHIME_TAP)

// The Click tick (owner, 16 Dec 7:09 PM; 7:22 PM "I can't hear any clicks": the first one, 8 ms of
// high-passed noise at about -26 dBFS with a 1.2 ms decay, was too faint for this speaker). Now a struck
// tick: 3.2 kHz with a 1.6 kHz body, 2.5 ms decay over 15 ms, peaking at 30 % of full scale (a chime
// peaks at 28 % after its trim, but rings for half a second, so the tick still reads far quieter).
// 7:37 PM, still silent: a 15 ms tick right after unmuting is lost while the amplifier wakes (a
// chime loses its first moment too, unnoticed). So the Haptics app keeps the speaker awake while it's
// open (audio_click_warm, 30 s after the last use) and the tick plays at once; cold, it gets a
// 250 ms lead and the buzz waits for it.
#define CLICK_LEAD_MS 250
#define CLICK_PEAK     0.85f   // the clack's peak, share of full scale (17 Dec: was ~0.35)
float audio_click_gain(int pct) { return click_curve_gain(pct); }   // Click volume as a sample gain (click_curve.h)
#define CLICK_WARM_LEAD_MS 10
#define CLICK_WARM_MS 30000
static volatile int64_t s_click_warm_until;   // ms; 0 = not warm
static bool click_warm(void) { return s_click_warm_until && esp_timer_get_time() / 1000 < s_click_warm_until; }
static int click_render(int16_t **out, float gain)
{
    // owner 9:02 PM, "click still has no sound": the low thump (120-220 Hz) is below what the little
    // speaker can play. A light "clack" it can: a woody knock, 1.4 kHz with a 3.1 kHz edge, ~4 ms
    const int lead = 0, len = SAMPLE_RATE * 10 / 1000, n = lead + len;
    int16_t *buf = heap_caps_calloc(n, sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!buf) return 0;
    // 17 Dec 11:06 AM, with the new 8-ohm speaker (owner): "more of a CLACK than a CLICK", higher and
    // sharper, and 100% only sounded medium. Now a bright snap: 3.4 kHz with a 5 kHz edge and a 2.2 kHz
    // body, decays of 0.6-2 ms, a 0.4 ms noise burst for the crack, normalised to 85 % of full scale
    // (was ~35 %: about +8 dB). Click volume is applied as a dB curve when it plays (CLICK_DB_RANGE).
    float *f = heap_caps_malloc(len * sizeof(float), MALLOC_CAP_SPIRAM);
    if (!f) { heap_caps_free(buf); return 0; }
    float peak = 1e-6f;
    uint32_t r = 0x9E3779B9u;
    for (int i = 0; i < len; i++) {
        float t = (float)i / SAMPLE_RATE;
        r = r * 1664525u + 1013904223u;
        float noise = (float)(int32_t)r / 2147483648.0f;
        float snap = 0.50f * sinf(2 * (float)M_PI * 3400 * t) * expf(-t / 0.0012f)
                   + 0.30f * sinf(2 * (float)M_PI * 5000 * t) * expf(-t / 0.0006f)
                   + 0.12f * sinf(2 * (float)M_PI * 2200 * t) * expf(-t / 0.0020f)
                   + 0.20f * noise * expf(-t / 0.0004f);
        f[i] = snap * fminf(1.0f, t / 0.0001f);
        if (fabsf(f[i]) > peak) peak = fabsf(f[i]);
    }
    for (int i = 0; i < len; i++) buf[lead + i] = (int16_t)(f[i] / peak * CLICK_PEAK * gain * 32767);
    heap_caps_free(f);
    *out = buf;
    return n;
}
bool audio_click_ready(void) { return click_warm(); }
int audio_click_lead_ms(void) { return click_warm() ? CLICK_WARM_LEAD_MS : CLICK_LEAD_MS; }
static void chime_silence(int ms);
// A chime to the speaker: the same samples on both channels, as they were stored before,
// a piece at a time (each write waits for room in the I2S queue, as the one long write did).
// The piece is copied out through internal RAM (27 Dec 16:59: the start chime choppy just after a restart, PSRAM busy
// with the face's card reads and a call starting): 1 KB of internal RAM, was 2 KB of PSRAM
#define CHIME_PIECE 256
static int16_t s_chime_st[CHIME_PIECE * 2];

// The speaker queue's empty buffers (chime_gap_logic.h): counted in the I2S ISR, taken before each piece of a chime.
// The callback is hooked as the speaker's channel is first enabled (a link wrap: the board package makes the channel
// and enables it at once, and a callback can only be set before)
static _Atomic uint32_t s_ovf_run, s_ovf_buf_bytes;
static bool IRAM_ATTR tx_ovf_cb(i2s_chan_handle_t h, i2s_event_data_t *e, void *ctx)
{
    (void)h; (void)ctx;
    atomic_fetch_add(&s_ovf_run, 1);
    if (e) atomic_store(&s_ovf_buf_bytes, (uint32_t)e->size);
    return false;
}
esp_err_t __real_i2s_channel_enable(i2s_chan_handle_t h);
esp_err_t __wrap_i2s_channel_enable(i2s_chan_handle_t h)
{
    static bool hooked;
    i2s_chan_info_t info;
    if (!hooked && h && i2s_channel_get_info(h, &info) == ESP_OK && info.dir == I2S_DIR_TX) {
        i2s_event_callbacks_t cbs = { .on_send_q_ovf = tx_ovf_cb };
        hooked = i2s_channel_register_event_callback(h, &cbs, NULL) == ESP_OK;
    }
    return __real_i2s_channel_enable(h);
}
static void chime_play(const int16_t *m, int n)
{
    while (n > 0) {
        int k = n > CHIME_PIECE ? CHIME_PIECE : n;
        audio_mono_to_stereo(m, s_chime_st, k);
        esp_codec_dev_write(s_spk, s_chime_st, k * 2 * sizeof(int16_t));
        m += k;
        n -= k;
    }
}
// A start or end chime: its gaps counted (one battery.log line), and its cushion (the first CHIME_CUSHION_MS, or all of
// a shorter one) told to audio_chime_cushion, which a call waits for before it goes on
#define CHIME_CUSHION_MS 60
static volatile int64_t s_cushion_at;   // ms: the playing chime's cushion is in the speaker's queue
static void chime_play_counted(const int16_t *m, int n)
{
    chime_gap_t g = { 0 };
    int cushion = chime_cushion_samples(n, SAMPLE_RATE, CHIME_CUSHION_MS), done = 0;
    bool told = false;
    int whole_ms = n / (SAMPLE_RATE / 1000);
    int64_t t0 = esp_timer_get_time();   // longer than the chime itself: something else was written between its pieces (29 Dec)
    while (n > 0) {
        int k = n > CHIME_PIECE ? CHIME_PIECE : n;
        audio_mono_to_stereo(m, s_chime_st, k);
        chime_gap_piece(&g, atomic_exchange(&s_ovf_run, 0));
        esp_codec_dev_write(s_spk, s_chime_st, k * 2 * sizeof(int16_t));
        m += k;
        n -= k;
        done += k;
        if (!told && done >= cushion) { told = true; s_cushion_at = esp_timer_get_time() / 1000; }
    }
    use_log("chime: %d pieces, gaps %d, worst %d ms, written in %d of %d ms", g.pieces, g.gaps,
            chime_gap_worst_ms(&g, atomic_load(&s_ovf_buf_bytes), SAMPLE_RATE), (int)((esp_timer_get_time() - t0) / 1000), whole_ms);
}
// a tick at Click volume: its samples scaled as they're copied out (the clack is stored at full size)
static void chime_play_gain(const int16_t *m, int n, float g)
{
    while (n > 0) {
        int k = n > CHIME_PIECE ? CHIME_PIECE : n;
        for (int i = 0; i < k; i++) s_chime_st[2 * i] = s_chime_st[2 * i + 1] = (int16_t)(m[i] * g);
        esp_codec_dev_write(s_spk, s_chime_st, k * 2 * sizeof(int16_t));
        m += k;
        n -= k;
    }
}
// Settings > Chimes: 0 Kalimba (default), 1 Bubble (owner, 10 Dec)
static int8_t s_chime_style = -1;
// Settings > Sound > Chime (owner, 11 Dec: pick like a voice); saved as 0-3, kept as they were
const char *audio_chime_name(int style)
{
    return style == 1 ? "Bubble (louder)" : style == 2 ? "Beep" : style == 3 ? "Bubble" : style == 4 ? "Marimba" :
           style == 5 ? "Glass bell" : style == 6 ? "Breath" : "Kalimba";
}
// Click volume, set in the Haptics app (owner, 16 Dec 10:15 PM): the speaker's gain for the ticks, as a
// share of the volume setting. The samples stay full size: halving them made the clack vanish twice.
static int s_click_vol = -1;
int audio_click_volume(void)
{
    if (s_click_vol < 0) {
        // "click_vol2" since the 20 Dec curve; until the slider is next moved, the old curve's "click_vol"
        // is read as the position that sounds the same
        uint8_t v = 100, old = 100;
        nvs_handle_t h;
        if (nvs_open("puffs", NVS_READONLY, &h) == ESP_OK) {
            if (nvs_get_u8(h, "click_vol2", &v) != ESP_OK && nvs_get_u8(h, "click_vol", &old) == ESP_OK)
                v = (uint8_t)click_curve_from_old(old);
            nvs_close(h);
        }
        s_click_vol = v > 100 ? 100 : v;
    }
    return s_click_vol;
}
void audio_set_click_volume(int pct)
{
    s_click_vol = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    nvs_handle_t h;
    if (nvs_open("puffs", NVS_READWRITE, &h) == ESP_OK) { nvs_set_u8(h, "click_vol2", (uint8_t)s_click_vol); nvs_commit(h); nvs_close(h); }
}
int audio_chime_style(void)
{
    if (s_chime_style < 0) {
        uint8_t v = 0;
        nvs_handle_t h;
        if (nvs_open("puffs", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "chime", &v); nvs_close(h); }
        s_chime_style = v <= 6 ? v : 0;
    }
    return s_chime_style;
}
static void chimes_make(void)
{
    int style = audio_chime_style();
    for (int v = 0; v < 4; v++) {
        heap_caps_free(s_chime_buf[v]);
        s_chime_buf[v] = NULL;
        s_chime_n[v] = chime_render(v & 1, (v & 2) ? 1.3f : 1.0f, &s_chime_buf[v], style);
    }
}
#define CHIME_MSG_RESTYLE 8
#define CHIME_MSG_WARM 9
#define CHIME_PIECE_Z 256
static void chime_silence(int ms)   // zeros to the speaker: the amplifier wakes on these, not on the tick
{
    static const int16_t z[CHIME_PIECE_Z] = { 0 };
    for (int n = SAMPLE_RATE * ms / 1000; n > 0; n -= CHIME_PIECE_Z) chime_play(z, n > CHIME_PIECE_Z ? CHIME_PIECE_Z : n);
}
static volatile int64_t s_chime_play_at;   // ms: when a chime last started playing
// A chime asked for and not yet played out, and when the last one ended (ms): the mic waits for
// both (owner, 17 Dec 5:18 PM: in chat, the chime after each answer, then listen)
static volatile bool s_chime_pending;
static volatile int64_t s_chime_end_at, s_chime_asked_at;
bool audio_chime_done(int tail_ms)
{
    int64_t now = esp_timer_get_time() / 1000;
    if (s_chime_pending && now - s_chime_asked_at < 3000) return false;   // (3 s: never stuck on a lost one)
    return now - s_chime_end_at >= tail_ms;
}
int64_t audio_chime_played_at(void) { return s_chime_play_at; }
static void chime_task(void *arg)
{
    int64_t t0 = esp_timer_get_time();
    chimes_make();
    s_chime_n[4] = error_render(&s_chime_buf[4]);
    s_chime_n[CHIME_CLICK] = click_render(&s_chime_buf[CHIME_CLICK], 1.0f);
    s_chime_n[CHIME_TAP] = click_render(&s_chime_buf[CHIME_TAP], 0.5f);
    ESP_LOGI(TAG, "chimes ready in %lld ms: %s", (esp_timer_get_time() - t0) / 1000, audio_chime_name(audio_chime_style()));
    for (;;) {
        int msg;
        if (xQueueReceive(s_chime_q, &msg, pdMS_TO_TICKS(s_click_warm_until || s_amp_on ? 1000 : 60000)) != pdTRUE) {
            if (s_click_warm_until && !click_warm()) {   // the Haptics app went quiet: the speaker sleeps again
                s_click_warm_until = 0;
                if (s_spk && !s_spk_held) spk_mute(true);
            }
            if (s_spk) amp_maybe_off(s_spk_held || click_warm());
            continue;
        }
        if (msg == CHIME_MSG_WARM) {
            if (s_spk && !audio_incognito()) {
                spk_vol(audio_volume());
                spk_mute(false);
                chime_silence(CLICK_LEAD_MS);   // wake it now
            }
            continue;
        }
        if (msg == CHIME_MSG_RESTYLE) {   // a new set picked: save it, make it, then play its start chime
            // below the screen while it works (owner, 11 Dec 7:55: at 9, above LVGL's 6 on this
            // core, making the sounds froze the picker's dots); back up to 9 to play
            vTaskPrioritySet(NULL, 4);
            nvs_handle_t h;
            if (nvs_open("puffs", NVS_READWRITE, &h) == ESP_OK) { nvs_set_u8(h, "chime", s_chime_style); nvs_commit(h); nvs_close(h); }
            chimes_make();
            vTaskPrioritySet(NULL, 9);
            ESP_LOGI(TAG, "chimes: %s", audio_chime_name(audio_chime_style()));
            msg = 1;
        }
        if (!s_spk || audio_incognito()) continue;
        int v = msg == 4 || IS_TICK(msg) ? msg : msg & 3;
        int16_t *buf = s_chime_buf[v];
        int n = s_chime_n[v];
        if (!n) continue;
        if (xQueuePeek(s_chime_q, &msg, 0) == pdTRUE) continue;   // another chime right behind it: play only that one
        if (IS_TICK(v) && audio_click_volume() == 0) continue;   // Click volume off
        spk_vol(audio_volume());   // ticks: Click volume goes into the samples, in dB (17 Dec)
        spk_mute(false);
        if (IS_TICK(v)) chime_silence(click_warm() ? CLICK_WARM_LEAD_MS : CLICK_LEAD_MS);
        if (!IS_TICK(v)) {   // the tick is no chime: it neither counts as one nor keeps the mic waiting
            test_note_chime(v == 4 ? 2 : (v & 1));
            s_chime_play_at = esp_timer_get_time() / 1000;
        }
        if (IS_TICK(v)) chime_play_gain(buf, n, audio_click_gain(audio_click_volume()));
        else chime_play_counted(buf, n);
        if (IS_TICK(v)) chime_silence(20);   // end on zeros: an awake amplifier holds the last samples
        if (!s_spk_held && !click_warm()) spk_mute(true);   // never cut the voice off
        if (!IS_TICK(v) && !uxQueueMessagesWaiting(s_chime_q)) {   // played out of the speaker
            s_chime_end_at = esp_timer_get_time() / 1000;
            s_chime_pending = false;
        }
    }
}

void audio_chime_warm(void)   // at boot: the chime task and its sounds, ready before the first press
{
    if (s_chime_q) return;
    s_chime_q = xQueueCreate(2, sizeof(int));
    // above the screen (LVGL runs at 6 on this core): at 5 a busy frame, like the
    // chat opening, left the I2S queue empty and the chime stuttered (10 Dec)
    xTaskCreatePinnedToCoreWithCaps(chime_task, "chime", 4096, NULL, 9, NULL, 0, MALLOC_CAP_SPIRAM);
}

void audio_chime_warm(void);
static void chime(bool rising, bool loud)
{
    if (!s_spk || audio_incognito()) return;
    audio_chime_warm();
    int msg = (rising ? 1 : 0) | (loud ? 2 : 0);
    s_chime_asked_at = esp_timer_get_time() / 1000;
    s_chime_pending = true;
    xQueueSend(s_chime_q, &msg, 0);
    s_chime_quiet_at = esp_timer_get_time() / 1000 + audio_chime_settle_ms();
}
void audio_chime(bool rising) { chime(rising, false); }
// The chime just asked for has its cushion in the speaker's queue (or none is coming): ms waited, at most max_ms
int audio_chime_cushion(int max_ms)
{
    int64_t t0 = esp_timer_get_time() / 1000, asked = s_chime_asked_at;
    while (s_chime_pending && s_cushion_at < asked && esp_timer_get_time() / 1000 - t0 < max_ms) vTaskDelay(pdMS_TO_TICKS(5));
    return (int)(esp_timer_get_time() / 1000 - t0);
}
// Never in Silent, never over the voice or a chime still ringing: then the buzz goes alone
bool audio_click(void) { return audio_click_at(false); }
bool audio_click_at(bool tap)
{
    if (!s_spk || audio_incognito() || s_spk_held || !s_chime_q) return false;
    if (audio_click_volume() == 0) return false;   // Click volume 0 %: no sound, and the buzz doesn't wait for one
    if (esp_timer_get_time() / 1000 < s_chime_play_at + 800 || uxQueueMessagesWaiting(s_chime_q)) return false;
    int msg = tap ? CHIME_TAP : CHIME_CLICK;
    if (s_click_warm_until) s_click_warm_until = esp_timer_get_time() / 1000 + CLICK_WARM_MS;
    return xQueueSend(s_chime_q, &msg, 0) == pdTRUE;
}
void audio_click_warm(void)
{
    if (!s_spk || audio_incognito() || !s_chime_q || audio_click_volume() == 0) return;
    bool was = click_warm();
    s_click_warm_until = esp_timer_get_time() / 1000 + CLICK_WARM_MS;
    int msg = CHIME_MSG_WARM;
    if (!was) xQueueSend(s_chime_q, &msg, 0);
}
void audio_set_chime_style(int style)
{
    s_chime_style = style >= 0 && style <= 6 ? style : 0;
    audio_chime_warm();   // saved and made in the chime task, off the screen's task (owner, 11 Dec 7:55)
    int msg = CHIME_MSG_RESTYLE;
    xQueueSend(s_chime_q, &msg, 0);
}
void audio_chime_loud(bool rising) { chime(rising, true); }
void audio_error_cue(void)   // a failed ask (not in Incognito)
{
    if (!s_spk || audio_incognito()) return;
    audio_chime_warm();
    int msg = 4;
    xQueueSend(s_chime_q, &msg, 0);
}   // the "your turn" chime: easier to notice

// how long after starting a chime the mic can open without hearing it as you
int audio_chime_settle_ms(void)
{
#if CONFIG_PUFFS_CHIME_BUBBLE
    return 450;
#else
    return 500;   // the last note's ring is down about 17 dB by then (0.2 s decay)
#endif
}

void audio_beep(int freq_hz, int ms)
{
    if (!s_spk || audio_incognito()) return;
    const int n = SAMPLE_RATE * ms / 1000;
    int16_t *buf = heap_caps_malloc(n * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!buf) return;
    for (int i = 0; i < n; i++) {
        // short fade in/out so it chirps instead of clicking
        float env = fminf(1.0f, fminf(i, n - i) / (SAMPLE_RATE * 0.01f));
        int16_t v = (int16_t)(sinf(2 * M_PI * freq_hz * i / SAMPLE_RATE) * 9000 * env);
        buf[2 * i] = buf[2 * i + 1] = v;
    }
    spk_mute(false);
    esp_codec_dev_write(s_spk, buf, n * 2 * sizeof(int16_t));
    spk_mute(true);
    free(buf);
}

// ------------------------------------------------------------------- helpers

static float dbfs(double sum_sq, int n)
{
    double rms = sqrt(sum_sq / n) / 32768.0;
    return rms > 0 ? fmaxf(-90.0f, 20.0f * log10f((float)rms)) : -90.0f;
}

static void preroll_push(const int16_t *s, size_t n)
{
    if (PREROLL_SAMPLES == 0) return;
    for (size_t i = 0; i < n; i++) {
        s_preroll[s_preroll_pos] = s[i];
        s_preroll_pos = (s_preroll_pos + 1) % PREROLL_SAMPLES;
    }
    s_preroll_fill = (s_preroll_fill + n > PREROLL_SAMPLES) ? PREROLL_SAMPLES : s_preroll_fill + n;
}

static EXT_RAM_BSS_ATTR uint8_t s_txbuf[sizeof(msg_hdr_t) + MSG_MAX_PAYLOAD];   // PSRAM: only memcpy'd

static bool send_msg(msg_type_t type, rec_kind_t kind, const void *data, size_t len, TickType_t wait)
{
    MessageBufferHandle_t mb = atomic_load(&s_mb);   // set while a recording is claimed (and a CLOSE owed): never freed under us
    if (!mb) return false;
    msg_hdr_t h = { .type = type, .kind = kind, .len = len };
    memcpy(s_txbuf, &h, sizeof(h));
    if (len) memcpy(s_txbuf + sizeof(h), data, len);
    return xMessageBufferSend(mb, s_txbuf, sizeof(h) + len, wait) > 0;
}

static void send_audio(const int16_t *s, size_t n)
{
    const uint8_t *p = (const uint8_t *)s;
    size_t bytes = n * sizeof(int16_t);
    while (bytes) {
        size_t len = bytes > MSG_MAX_PAYLOAD ? MSG_MAX_PAYLOAD : bytes;
        // Never block the mics: if the card is too slow, drop and count it.
        if (!send_msg(MSG_AUDIO, 0, p, len, 0)) {
            atomic_fetch_add(&s_dropped, len);
            atomic_fetch_add(&s_note_lost, len);
            atomic_fetch_add(&s_rec_dropped, len);
        }
        p += len;
        bytes -= len;
    }
}

// The stream buffer for a recording (note_buf_logic.h): only sizes that fit are asked for (a failed ask trips mem_rescue)
static size_t nb_largest(void *ctx) { (void)ctx; return heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM); }
static void *nb_take(void *ctx, size_t bytes) { (void)ctx; return xMessageBufferCreateWithCaps(bytes, MALLOC_CAP_SPIRAM); }
static void nb_rescue(void *ctx) { (void)ctx; mem_rescue_give(); bigbuf_trim_all(); }

// A CLOSE that found no room (the card stalled past the buffer): tried again, without waiting, until it goes in
static void close_owed_send(TickType_t wait)
{
    int k = atomic_load(&s_close_owed);
    if (k != SESS_NONE && send_msg(MSG_CLOSE, (rec_kind_t)k, NULL, 0, wait)) {
        atomic_store(&s_close_owed, SESS_NONE);
        use_log("note: late close went in");
    }
}

static int64_t s_ambient_retry_at_us;

static void session_refused(rec_kind_t kind)
{
    if (kind == REC_AMBIENT) {
        // don't retry (and complain) on every word; try again in a minute
        s_ambient_retry_at_us = esp_timer_get_time() + 60LL * 1000000;
    }
    if (kind == REC_NOTE && s_note_done) {   // never started: told and logged like any other
        static EXT_RAM_BSS_ATTR vn_rec_t none;
        none = (vn_rec_t){ .id = "none", .chat = atomic_load(&s_note_chat), .end = VN_END_CARD, .peak_db = -90 };
        s_note_done(&none);
    }
    app_post(EV_REC_FAILED, kind);
}

static void session_open(rec_kind_t kind, bool with_preroll)
{
    uint64_t need = (kind == REC_NOTE) ? MIN_FREE_NOTE : MIN_FREE_AMBIENT;
    if (!storage_ready() || storage_free_bytes() < need) {
        storage_event("recording: not started (card %s, %llu MB free)", storage_ready() ? "mounted" : "missing",
                      (unsigned long long)(storage_free_bytes() >> 20));
        session_refused(kind);
        return;
    }
    // the last file's CLOSE first, if it's still owed (it must reach the writer before this OPEN)
    close_owed_send(pdMS_TO_TICKS(2000));
    if (atomic_load(&s_close_owed) != SESS_NONE) {
        use_log("note: not started, the card has held the last file's close for 2 s");
        session_refused(kind);
        return;
    }
    // The buffer: kept from a file still being written, else taken now (the writer frees it only after a CLOSE, under
    // the lock, when no recording has claimed it; the claim is made under the same lock, so it can't go between)
    size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    bool fresh = false, rescued = false;
    unsigned kb = 0;
    xSemaphoreTake(s_mb_lock, portMAX_DELAY);
    if (!atomic_load(&s_mb)) {
        note_buf_ops_t ops = { nb_largest, nb_take, kind == REC_NOTE ? nb_rescue : NULL, NULL };   // ambient: no rescue
        MessageBufferHandle_t mb = note_buf_take(&ops, &kb, &rescued);
        if (mb) { atomic_store(&s_mb_kb, kb); atomic_store(&s_mb, mb); fresh = true; }
    }
    bool have = atomic_load(&s_mb) != NULL;
    if (have) atomic_store(&s_mb_claimed, true);
    xSemaphoreGive(s_mb_lock);
    if (!have) {
        use_log("note: no stream buffer, not started (PSRAM largest %u KB, after the rescue %u KB)", (unsigned)(largest / 1024),
                (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        session_refused(kind);
        return;
    }
    if (fresh) xSemaphoreGive(s_mb_ready);   // the writer waits for a buffer to read
    use_log("note: stream buffer %u KB (largest %u KB)%s%s", atomic_load(&s_mb_kb), (unsigned)(largest / 1024),
            fresh ? "" : ", kept from the last file", rescued ? ", after the rescue" : "");
    atomic_store(&s_note_lost, 0);
    atomic_store(&s_rec_dropped, 0);
    // Control messages must not be lost; wait for room if needed.
    if (!send_msg(MSG_OPEN, kind, NULL, 0, pdMS_TO_TICKS(2000))) use_log("note: open waited 2 s for room (card stalled)");
    atomic_store(&s_session, kind);
    atomic_store(&s_session_ms, 0);
    if (with_preroll && s_preroll_fill) {
        // oldest sample first
        size_t start = (s_preroll_pos + PREROLL_SAMPLES - s_preroll_fill) % PREROLL_SAMPLES;
        size_t first = PREROLL_SAMPLES - start;
        if (first > s_preroll_fill) first = s_preroll_fill;
        send_audio(s_preroll + start, first);
        send_audio(s_preroll, s_preroll_fill - first);
        atomic_store(&s_session_ms, s_preroll_fill * 1000 / SAMPLE_RATE);
    }
    app_post(EV_REC_STARTED, kind);
    ESP_LOGI(TAG, "recording started: internal RAM free %u KB (largest %u KB)",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
}

static void session_close(void)
{
    int kind = atomic_load(&s_session);
    if (kind == SESS_NONE) return;
    unsigned dropped = atomic_load(&s_rec_dropped);
    if (dropped)
        use_log("note: dropped %u B (%u ms), the %u KB stream buffer was full", dropped,
                (unsigned)((uint64_t)dropped * 1000 / (2 * SAMPLE_RATE)), atomic_load(&s_mb_kb));
    // the claim goes before the CLOSE: the writer looks only after a CLOSE, so it can't free the buffer before this one
    // is in, and when it has this one, nothing more is coming from this recording
    atomic_store(&s_mb_claimed, false);
    if (!send_msg(MSG_CLOSE, (rec_kind_t)kind, NULL, 0, pdMS_TO_TICKS(2000))) {
        atomic_store(&s_close_owed, kind);   // the buffer stays (the writer can't free it without this CLOSE)
        use_log("note: close waited 2 s for room (card stalled), sent when it fits");
    }
    atomic_store(&s_session, SESS_NONE);
}

// ------------------------------------------------------------- capture task

static void capture_task(void *arg)
{
    int16_t *in = heap_caps_malloc(FRAME_SAMPLES * IN_CHANNELS * sizeof(int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    int16_t *mono = heap_caps_malloc(FRAME_SAMPLES * sizeof(int16_t), MALLOC_CAP_INTERNAL);
    assert(in && mono);

    float noise_floor = -60.0f;
    int near_hold = 0;
    int voice_run_ms = 0;     // recent voice, for starting
    int quiet_ms = 0;         // time since last voice, for stopping
    // Your voice, not the room's (owner, 11 Dec: a noisy room with people
    // talking never let a question end). While you ask, the detector learns
    // how loud YOU are (close to the mics, much louder than voices across the
    // room) and counts only sound within 10 dB of that as you talking; the
    // level it learned fades 0.2 dB a second. Tried offline on speech with
    // five-voice chatter 10-20 dB under it: ends 1.6 s after you stop, and
    // never inside a 1.5 s pause (the room-level rule alone never ended).
    float talker = -90.0f, lv5[5] = { -90, -90, -90, -90, -90 };
    int lv5_i = 0, ask_quiet_ms = 0;
    uint32_t session_ms = 0;

    int diag_ok = 0, diag_fail = 0, diag_zero = 0;   // mic health, logged every 5 s
    int64_t diag_at = esp_timer_get_time() + 5000000;
    s_capture_th = xTaskGetCurrentTaskHandle();
    for (;;) {
        close_owed_send(0);   // a stalled card's owed CLOSE, as soon as there's room (no-op almost always)
        // Nothing listening: the ES7210 off, nothing read (battery, 17 Dec 10:36 PM). It opens
        // again for an ask, a note, a follow-up window, the voice playing, or a hold.
        bool want = atomic_load(&s_ptt_on) || atomic_load(&s_session) != SESS_NONE ||
                    atomic_load(&s_note_req) || atomic_load(&s_ambient_enabled) ||
                    atomic_load(&s_mic_holds) || (TALK_OVER_ON && s_spk_held) || MIC_ALWAYS || live_on();
        if (!want) {
            if (s_mic_is_open) {
                esp_codec_dev_close(s_mic);
                s_mic_is_open = false;
                s_level = s_level_ch[0] = s_level_ch[1] = -90.0f;
                voice_run_ms = 0;
                atomic_store(&s_voice_run_ms, 0);
                ESP_LOGI(TAG, "mic: off (nothing listening)");
            }
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(pwrsleep_light_on() ? 1000 : 50));   // leaving the light dot pokes it
            continue;
        }
        if (!s_mic_is_open) {
            int64_t t0 = esp_timer_get_time();
            codec_wake();
            if (esp_codec_dev_open(s_mic, &s_fs) != ESP_CODEC_DEV_OK) {
                ESP_LOGE(TAG, "mic: could not reopen");
                vTaskDelay(pdMS_TO_TICKS(100));
                continue;
            }
            esp_codec_dev_set_in_gain(s_mic, CONFIG_PUFFS_MIC_GAIN_DB);
            s_mic_is_open = true;
            s_preroll_fill = 0;   // nothing old goes into a question
            voice_run_ms = 0;
            quiet_ms = 0;
            s_mic_open_ms = (int)((esp_timer_get_time() - t0) / 1000);
            ESP_LOGI(TAG, "mic: on in %d ms", s_mic_open_ms);
            diag_at = esp_timer_get_time() + 5000000;
            diag_ok = diag_fail = diag_zero = 0;
        }
        if (esp_timer_get_time() > diag_at) {
            ESP_LOGI(TAG, "mic: %d frames read, %d failed, %d all-zero; level %.0f dBFS",
                     diag_ok, diag_fail, diag_zero, s_level);
            diag_ok = diag_fail = diag_zero = 0;
            diag_at = esp_timer_get_time() + 5000000;
        }
        if (esp_codec_dev_read(s_mic, in, FRAME_SAMPLES * IN_CHANNELS * sizeof(int16_t)) != ESP_CODEC_DEV_OK) {
            diag_fail++;
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        diag_ok++;
#if CONFIG_PUFFS_TEST_HOOKS
        test_audio_frame(in, FRAME_SAMPLES, IN_CHANNELS);   // the Mac's test audio in place of the mics
#endif
        {
            bool z = true;
            for (int i = 0; i < FRAME_SAMPLES * IN_CHANNELS && z; i++) z = in[i] == 0;
            diag_zero += z;
        }

        double sq = 0, sq0 = 0, sq1 = 0;
        for (int i = 0; i < FRAME_SAMPLES; i++) {
            int32_t l = in[i * 2], r = in[i * 2 + 1];
            int16_t m = (int16_t)((l + r) / 2);
            mono[i] = m;
            sq += (double)m * m;
            sq0 += (double)l * l;
            sq1 += (double)r * r;
        }
#if CONFIG_PUFFS_TALK_OVER || CONFIG_PUFFS_LIVE_VOICE
        // the voice is playing: hear past it (the canceller opens with the answer, closes after)
        static int barge_ms, raw_n, clean_n;
        static double raw_e, clean_e;
        bool live = live_on();
        bool over = live || (TALK_OVER_ON && s_spk_held && !s_spk_sample);
        bool fresh = over && !s_aec;
        if (over && (s_aec || aec_open())) {   // not for a voice sample
            if (fresh) barge_ms = -800;   // the canceller's first ~0.8 s is it learning the room: never a barge
            double rq = sq, cq = 0;
            aec_frame(mono);
            for (int i = 0; i < FRAME_SAMPLES; i++) cq += (double)mono[i] * mono[i];
            sq = cq;
            raw_e += rq; clean_e += cq; raw_n++; clean_n++;
            float lc = dbfs(cq, FRAME_SAMPLES);
            barge_ms = lc > (float)BARGE_DBFS ? barge_ms + FRAME_MS : (barge_ms > FRAME_MS ? barge_ms - FRAME_MS : 0);
            if (TALK_OVER_ON && !live && barge_ms >= BARGE_MS) {   // (in a live call OpenAI decides who has the floor)
                barge_ms = -100000;   // once per answer
                ESP_LOGI(TAG, "you talked over the answer (%.0f dBFS after echo removal): interrupting", lc);
                app_post(EV_VOICE_BARGE, 0);
            }
        } else if (s_aec) {
            // one line per answer: how much of the speaker the canceller took out (raw vs cleaned)
            if (raw_n) ESP_LOGI(TAG, "echo canceller: mics %.0f dBFS while it talked, %.0f after removal (%d frames)",
                                dbfs(raw_e, raw_n * FRAME_SAMPLES), dbfs(clean_e, clean_n * FRAME_SAMPLES), raw_n);
            raw_e = clean_e = 0; raw_n = clean_n = 0; barge_ms = 0;
            aec_close();
        }
        if (live) {
            // no canceller (out of memory): what the speaker says would come straight back, so nothing is sent
            if (!s_aec) memset(mono, 0, FRAME_SAMPLES * sizeof(int16_t));
            void (*mic)(const int16_t *, size_t) = s_live_mic;
            if (mic) mic(mono, FRAME_SAMPLES);
        }
#endif
        float level = dbfs(sq, FRAME_SAMPLES);
        s_level = level;
        s_level_ch[0] = dbfs(sq0, FRAME_SAMPLES);
        s_level_ch[1] = dbfs(sq1, FRAME_SAMPLES);

        // Voice detector: track the background level (drops fast, rises
        // slowly), and call anything well above it "voice".
        if (level < noise_floor) noise_floor += (level - noise_floor) * 0.2f;
        else                     noise_floor += (level - noise_floor) * 0.002f;
        float threshold = fmaxf(noise_floor + CONFIG_PUFFS_VAD_MARGIN_DB, (float)CONFIG_PUFFS_VAD_MIN_DBFS);
        bool voice = level > threshold;
        voice_run_ms = voice ? voice_run_ms + FRAME_MS : (voice_run_ms > FRAME_MS ? voice_run_ms - FRAME_MS : 0);
        quiet_ms = voice ? 0 : quiet_ms + FRAME_MS;
        if (atomic_exchange(&s_near_reset, false)) { talker = -90.0f; ask_quiet_ms = 0; near_hold = 40; atomic_store(&s_near_heard, false); }
        lv5[lv5_i] = level;
        lv5_i = (lv5_i + 1) % 5;
        float e5 = 0;
        for (int k = 0; k < 5; k++) e5 += powf(10.0f, lv5[k] / 10.0f);
        float smooth = 10.0f * log10f(e5 / 5 + 1e-12f);   // the last 100 ms
        // 6 dB over the room is enough while you ask (owner, 11 Dec: a voice only
        // 6-8 dB over the room never counted at the usual 12 dB, and the ask ended)
        bool loudish = smooth > fmaxf(noise_floor + 6.0f, (float)CONFIG_PUFFS_VAD_MIN_DBFS);
        // the first 800 ms are the chime and the press, never you: not learned from
        // (owner, 11 Dec: the chime set the level, your voice never counted, cut at 15 s)
        if (near_hold > 0) { near_hold--; loudish = false; }
        if (loudish && smooth > talker) talker += (smooth - talker) * 0.3f;
        talker -= 0.004f;   // faster let room talk pass for you (11 Dec simulation)
        // within 6 dB of your own level: people talking nearby stay under it (10 dB kept asks open)
        bool near = loudish && smooth > talker - 6.0f;
        if (near) atomic_store(&s_near_heard, true);
        ask_quiet_ms = near ? 0 : ask_quiet_ms + FRAME_MS;
        atomic_store(&s_voice_run_ms, (int)voice_run_ms);
        atomic_store(&s_quiet_ms, quiet_ms);   // this morning's pause detection for asks too (owner's pick, 11 Dec)

        int sess = atomic_load(&s_session);

        // --- a voice note starts or stops
        int req = atomic_exchange(&s_note_req, NOTE_REQ_NONE);
        if (req == NOTE_REQ_STOP && sess == REC_NOTE) {
            session_close();
        } else if (req == NOTE_REQ_START && sess != REC_NOTE) {
            if (sess == REC_AMBIENT) session_close();
            atomic_store(&s_note_paused, false);
            atomic_store(&s_note_card_bad, false);
            atomic_store(&s_note_pause_ms, 0);
            atomic_store(&s_note_level, 0);
            atomic_store(&s_note_why, VN_END_STOP);
            session_open(REC_NOTE, false);   // from the press on: what came before it wasn't meant for the note
            quiet_ms = 0;
            session_ms = 0;
        }
        sess = atomic_load(&s_session);

        // --- automatic stops
        if (sess == REC_NOTE) {
            bool too_long = atomic_load(&s_session_ms) >= CONFIG_PUFFS_NOTE_MAX_SEC * 1000u;
            bool silent = CONFIG_PUFFS_NOTE_SILENCE_STOP_SEC > 0 &&
                          quiet_ms >= CONFIG_PUFFS_NOTE_SILENCE_STOP_SEC * 1000;
            bool card = atomic_load(&s_note_card_bad);   // full or gone: what's written is kept
            if (too_long || silent || card) {
                ESP_LOGI(TAG, "note auto-stop (%s)", card ? "card" : too_long ? "max length" : "silence");
                atomic_store(&s_note_why, card ? VN_END_CARD : VN_END_LIMIT);
                session_close();
            }
        } else if (sess == REC_AMBIENT) {
            if (!atomic_load(&s_ambient_enabled) || quiet_ms >= CONFIG_PUFFS_VAD_HANGOVER_MS) {
                session_close();
            } else if (session_ms >= CONFIG_PUFFS_SEGMENT_MAX_SEC * 1000) {
                session_close();                      // roll over to a new file
                session_open(REC_AMBIENT, false);
                session_ms = 0;
            }
        } else if (atomic_load(&s_ambient_enabled) && voice_run_ms >= 200 &&
                   esp_timer_get_time() >= s_ambient_retry_at_us) {
            session_open(REC_AMBIENT, true);
            session_ms = 0;
        }

        // --- audio out (a question to Claude is not also recorded: the
        // always-on file skips those frames and carries on afterwards)
        bool note = atomic_load(&s_session) == REC_NOTE;
        if (note && atomic_load(&s_note_paused)) {
            atomic_fetch_add(&s_note_pause_ms, FRAME_MS);   // the file waits, open: nothing is kept
        } else if (atomic_load(&s_session) != SESS_NONE && !atomic_load(&s_ptt_on) && !(note && live_on())) {
            // (a call while a note records, from Messages: like a question to Claude, the call isn't in the note)
            if (note) {
                int v = vn_level(level);
                if (v > atomic_load(&s_note_level)) atomic_store(&s_note_level, v);
            }
            send_audio(mono, FRAME_SAMPLES);
            session_ms += FRAME_MS;
            atomic_fetch_add(&s_session_ms, FRAME_MS);
        } else {
            session_ms = 0;
        }
        preroll_push(mono, FRAME_SAMPLES);
        wake_feed(mono, FRAME_SAMPLES);   // no-op unless shelf mode is listening

        // --- push-to-talk question for Claude
        ptt_rec_t *q = atomic_load(&s_ptt_on) ? s_ptt : NULL;
        if (q && atomic_exchange(&s_ptt_preroll, false) && atomic_load(&q->n) == 0 && PREROLL_SAMPLES) {
            // the words that started it are already behind us: the ring's last ~PREROLL ms go first
            size_t n = s_preroll_fill, start = (s_preroll_pos + PREROLL_SAMPLES - n) % PREROLL_SAMPLES;
            size_t a = n < PREROLL_SAMPLES - start ? n : PREROLL_SAMPLES - start;
            ptt_rec_put(q, s_preroll + start, a, ptt_piece);
            ptt_rec_put(q, s_preroll, n - a, ptt_piece);
        }
        if (q) ptt_rec_put(q, mono, FRAME_SAMPLES, ptt_piece);
    }
}

// -------------------------------------------------------------- writer task

// The recording's stdio buffer, only while a file is open (22 Dec: it held 8 KB of internal RAM from boot on, through
// every call and drawing). Internal while IRAM_FILEBUF_FLOOR stays free after it, else PSRAM (the card then takes it a
// sector at a time: slower, plenty for 32 KB/s of sound)
static atomic_uint s_filebuf_in;   // bytes of internal RAM it holds now
static char *filebuf_take(void)
{
    char *b = NULL;
    if (iram_room(heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                  FILE_BUF_BYTES, IRAM_FILEBUF_FLOOR))
        b = heap_caps_malloc(FILE_BUF_BYTES, MALLOC_CAP_INTERNAL);
    if (b) atomic_store(&s_filebuf_in, FILE_BUF_BYTES);
    else b = heap_caps_malloc(FILE_BUF_BYTES, MALLOC_CAP_SPIRAM);
    return b;
}
static void filebuf_give(char **b)
{
    heap_caps_free(*b);
    *b = NULL;
    atomic_store(&s_filebuf_in, 0);
}
unsigned audio_filebuf_internal(void) { return atomic_load(&s_filebuf_in); }

// After a CLOSE: the stream buffer goes back if nothing is coming (no recording claimed or on, nothing queued, no CLOSE
// owed). The capture task sets the session to none just after its CLOSE goes in: a short wait for that, not a miss.
static void stream_buf_give_back(void)
{
    for (int i = 0; i < 20 && atomic_load(&s_session) != SESS_NONE && !atomic_load(&s_mb_claimed); i++)
        vTaskDelay(pdMS_TO_TICKS(5));
    xSemaphoreTake(s_mb_lock, portMAX_DELAY);   // the capture side holds it only to take a buffer and claim it
    MessageBufferHandle_t mb = atomic_load(&s_mb);
    bool idle = mb && !atomic_load(&s_mb_claimed) && atomic_load(&s_session) == SESS_NONE &&
                atomic_load(&s_close_owed) == SESS_NONE && xMessageBufferIsEmpty(mb) == pdTRUE;
    if (idle) {
        atomic_store(&s_mb, NULL);
        vMessageBufferDeleteWithCaps(mb);
    }
    xSemaphoreGive(s_mb_lock);
    if (idle) ESP_LOGI(TAG, "stream buffer given back (%u KB); PSRAM largest %u KB", atomic_load(&s_mb_kb),
                       (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}

static void writer_task(void *arg)
{
    uint8_t *rx = heap_caps_malloc(sizeof(msg_hdr_t) + MSG_MAX_PAYLOAD, MALLOC_CAP_SPIRAM);
    char *filebuf = NULL;   // taken at MSG_OPEN, given back at MSG_CLOSE
    assert(rx);

    FILE *f = NULL;
    bool failed = false;
    uint32_t written = 0;
    char path[96], part[104];
    static EXT_RAM_BSS_ATTR vn_wave_t wave;   // this note's shape, made as it's written
    static EXT_RAM_BSS_ATTR vn_rec_t rec;
    uint32_t synced = 0;
    int64_t began = 0;

    for (;;) {
        // only this task frees the buffer, so the one it waits on can't go away under it
        MessageBufferHandle_t mb = atomic_load(&s_mb);
        if (!mb) { xSemaphoreTake(s_mb_ready, portMAX_DELAY); continue; }   // none until a recording opens
        size_t n = xMessageBufferReceive(mb, rx, sizeof(msg_hdr_t) + MSG_MAX_PAYLOAD, portMAX_DELAY);
        if (n < sizeof(msg_hdr_t)) continue;
        msg_hdr_t h;
        memcpy(&h, rx, sizeof(h));
        const uint8_t *payload = rx + sizeof(h);

        switch (h.type) {
        case MSG_OPEN:
            if (f) fclose(f);   // shouldn't happen; never leave a file open
            storage_new_name(path, sizeof(path), h.kind == REC_NOTE ? "note" : "amb");
            snprintf(part, sizeof(part), "%s.part", path);
            f = fopen(part, "wb");
            failed = (f == NULL);
            written = synced = 0;
            began = wallclock_valid() ? (int64_t)time(NULL) : 0;
            vn_wave_reset(&wave);
            rec.peak_db = -90;
            if (f) {
                if (!filebuf) filebuf = filebuf_take();
                if (filebuf) setvbuf(f, filebuf, _IOFBF, FILE_BUF_BYTES);   // none: stdio's own small one
                wav_write_header(f, SAMPLE_RATE, 1, 0);
            } else {
                storage_event("recording: can't create %s (errno %d), card %s, %llu MB free", part, errno,
                              storage_ready() ? "mounted" : "missing", (unsigned long long)(storage_free_bytes() >> 20));
            }
            break;

        case MSG_AUDIO:
            if (f && !failed && fwrite(payload, 1, h.len, f) != h.len) {
                failed = true;
                storage_event("recording: write failed after %lu bytes (errno %d)", (unsigned long)written, errno);
                clearerr(f);
                atomic_store(&s_note_card_bad, true);   // the capture task ends the note; what's written is kept
            }
            if (!f) atomic_store(&s_note_card_bad, true);
            if (!f || failed) { atomic_fetch_add(&s_note_lost, h.len); break; }
            written += h.len;
            for (size_t o = 0; o + FRAME_SAMPLES * 2 <= h.len; o += FRAME_SAMPLES * 2) {
                double e = 0;
                for (int i = 0; i < FRAME_SAMPLES; i++) {
                    int16_t v;
                    memcpy(&v, payload + o + i * 2, 2);
                    e += (double)v * v;
                }
                float db = dbfs(e, FRAME_SAMPLES);
                vn_wave_add(&wave, db);
                if (db > rec.peak_db) rec.peak_db = db;
            }
            // a crash or a pulled battery loses the last 15 s, not the meeting (storage.c mends the .part at boot)
            if (written - synced >= NOTE_SYNC_BYTES) {
                synced = written;
                fflush(f);
                fsync(fileno(f));
            }
            break;

        case MSG_CLOSE:
            ESP_LOGI(TAG, "closing note: internal RAM free %u KB (lowest %u KB), writer stack left %u B",
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)uxTaskGetStackHighWaterMark(NULL));
            if (f) {
                if (written) failed = false;   // the card gave out partway: the part that's there is a whole file
                wav_finalize(f, SAMPLE_RATE, 1, written);
                if (fclose(f) != 0) { failed = true; storage_event("recording: close failed (errno %d)", errno); }
                f = NULL;
                filebuf_give(&filebuf);   // flushed and closed: the buffer goes back
                if (!failed && rename(part, path) != 0) {
                    int err = errno;
                    // a recording from the same second already has this name (several
                    // short ones in a row, 10 Dec): keep both, as "..._2.wav"
                    char alt[sizeof(path) + 4];
                    const char *dot = strrchr(path, '.');
                    snprintf(alt, sizeof(alt), "%.*s_2%s", dot ? (int)(dot - path) : (int)strlen(path), path, dot ? dot : "");
                    if (err == EEXIST && strlen(alt) < sizeof(path) && rename(part, alt) == 0) memcpy(path, alt, strlen(alt) + 1);
                    else { failed = true; storage_event("recording: rename failed (errno %d)", err); }
                }
            }
            if (!failed) ESP_LOGI(TAG, "saved %s (%.1f s)", path, written / 2.0 / SAMPLE_RATE);
            if (h.kind == REC_NOTE) {
                const char *base = strrchr(path, '/');
                snprintf(rec.id, sizeof(rec.id), "%s", base ? base + 1 : path);
                char *dot = strrchr(rec.id, '.');
                if (dot) *dot = 0;
                rec.chat = atomic_load(&s_note_chat);
                rec.end = atomic_load(&s_note_why);
                rec.rec_ms = (uint32_t)((uint64_t)written * 1000 / (2 * SAMPLE_RATE));
                rec.pause_ms = atomic_load(&s_note_pause_ms);
                rec.lost_ms = (uint32_t)((uint64_t)atomic_load(&s_note_lost) * 1000 / (2 * SAMPLE_RATE));
                rec.saved = !failed;
                rec.at = began;
                vn_wave_bars(&wave, rec.bars);
                if (s_note_done) s_note_done(&rec);
            }
            app_post(failed ? EV_REC_FAILED : EV_REC_SAVED, h.kind);
            stream_buf_give_back();   // the file is closed: the buffer goes back unless the next one has it
            break;
        }
    }
}

esp_err_t audio_start(void)
{
    if (PREROLL_SAMPLES) {
        s_preroll = heap_caps_calloc(PREROLL_SAMPLES, sizeof(int16_t), MALLOC_CAP_SPIRAM);
        if (!s_preroll) return ESP_ERR_NO_MEM;
    }
    // the stream buffer is taken per recording (session_open), not here: 256 KB of PSRAM free while nothing records
    s_mb_lock = xSemaphoreCreateMutexStatic(&s_mb_lock_mem);
    s_mb_ready = xSemaphoreCreateBinaryStatic(&s_mb_ready_mem);
    // 6 KB for the echo canceller, in PSRAM: the capture task never writes flash (16 Dec: 4 KB of internal RAM back)
    xTaskCreatePinnedToCoreWithCaps(capture_task, "capture", 6144, NULL, 10, NULL, 1, MALLOC_CAP_SPIRAM);
    xTaskCreatePinnedToCoreWithCaps(writer_task, "writer", 4096, NULL, 6, NULL, 0, MALLOC_CAP_SPIRAM);
    return ESP_OK;
}

void audio_power_down(void)
{
    audio_set_ambient(false);
    if (audio_note_active()) audio_note_stop(VN_END_OFF);
    for (int i = 0; i < 100 && atomic_load(&s_session) != SESS_NONE; i++) vTaskDelay(pdMS_TO_TICKS(20));
    vTaskDelay(pdMS_TO_TICKS(300));   // let the writer finish the file on the card
    if (s_spk) esp_codec_dev_close(s_spk);
    if (s_mic) esp_codec_dev_close(s_mic);
}
