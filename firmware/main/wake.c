// wake.c: Wake word for shelf mode: say "Hi Jolly" (or another built-in word) instead
// (the header, wake.h, describes how it is used)
#include "wake.h"
#include "sdkconfig.h"

#if CONFIG_PUFFS_WAKE_WORD
#include <stdatomic.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "esp_wn_iface.h"
#include "esp_wn_models.h"
#include "model_path.h"
#include "app.h"
#include "mww.h"
#include "storage.h"
#include <math.h>
#include "esp_system.h"

static const char *TAG = "wake";
static const esp_wn_iface_t *s_wn;
static model_iface_data_t *s_wd;
static StreamBufferHandle_t s_sb;
static atomic_bool s_armed, s_flush;
static int s_chunk;              // samples per detect() call (30 ms)
static char s_word[48];

// While the wake word model is being set up (only then, and only on the task
// doing it), the speech library's allocations go to PSRAM instead of internal
// RAM: it otherwise took ~50 KB of internal RAM at its peak and kept 20 KB,
// leaving too little for Wi-Fi. DMA and executable memory are left alone.
// The wrappers sit in IRAM: allocations also happen with the flash cache off.
static TaskHandle_t s_to_psram;
static inline IRAM_ATTR bool redirect(uint32_t caps)
{
    return s_to_psram && !(caps & (MALLOC_CAP_DMA | MALLOC_CAP_EXEC)) &&
           xTaskGetCurrentTaskHandle() == s_to_psram;
}
static inline uint32_t psram_caps(uint32_t caps) { return (caps & ~MALLOC_CAP_INTERNAL) | MALLOC_CAP_SPIRAM; }
void *__real_heap_caps_malloc(size_t n, uint32_t caps);
void *__real_heap_caps_calloc(size_t c, size_t n, uint32_t caps);
void *__real_heap_caps_aligned_alloc(size_t a, size_t n, uint32_t caps);
void *__real_heap_caps_aligned_calloc(size_t a, size_t c, size_t n, uint32_t caps);
void *__real_malloc(size_t n);
void *__real_calloc(size_t c, size_t n);
IRAM_ATTR void *__wrap_heap_caps_malloc(size_t n, uint32_t caps)
{
    void *p = redirect(caps) ? __real_heap_caps_malloc(n, psram_caps(caps)) : NULL;
    return p ? p : __real_heap_caps_malloc(n, caps);
}
IRAM_ATTR void *__wrap_heap_caps_calloc(size_t c, size_t n, uint32_t caps)
{
    void *p = redirect(caps) ? __real_heap_caps_calloc(c, n, psram_caps(caps)) : NULL;
    return p ? p : __real_heap_caps_calloc(c, n, caps);
}
IRAM_ATTR void *__wrap_heap_caps_aligned_alloc(size_t a, size_t n, uint32_t caps)
{
    void *p = redirect(caps) ? __real_heap_caps_aligned_alloc(a, n, psram_caps(caps)) : NULL;
    return p ? p : __real_heap_caps_aligned_alloc(a, n, caps);
}
IRAM_ATTR void *__wrap_heap_caps_aligned_calloc(size_t a, size_t c, size_t n, uint32_t caps)
{
    void *p = redirect(caps) ? __real_heap_caps_aligned_calloc(a, c, n, psram_caps(caps)) : NULL;
    return p ? p : __real_heap_caps_aligned_calloc(a, c, n, caps);
}
IRAM_ATTR void *__wrap_malloc(size_t n)
{
    void *p = redirect(0) ? __real_heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : NULL;
    return p ? p : __real_malloc(n);
}
IRAM_ATTR void *__wrap_calloc(size_t c, size_t n)
{
    void *p = redirect(0) ? __real_heap_caps_calloc(c, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : NULL;
    return p ? p : __real_calloc(c, n);
}

bool wake_available(void) { return s_wd != NULL; }

// Settings > Sound > Wake word, saved in flash ("wakeword"): 0 off, 1 "Hey
// Muse" (Espressif's WakeNet), 2 "Hey Puffs" (our microWakeWord model, from
// the card). Hey Muse is the default until Hey Puffs has passed a false-wake test.
static int s_choice = -1;
int wake_choice(void)
{
    if (s_choice < 0) {
        uint8_t v = 1;
        nvs_handle_t n;
        if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "wakeword", &v); nvs_close(n); }
        s_choice = v > 2 ? 2 : v;
    }
    if (s_choice == 2 && !mww_ready()) return 1;   // no Hey Puffs model: Hey Muse
    return s_choice;
}
void wake_set_choice(int c)
{
    s_choice = c;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) { nvs_set_u8(n, "wakeword", (uint8_t)c); nvs_commit(n); nvs_close(n); }
    atomic_store(&s_flush, true);
    ESP_LOGI(TAG, "wake word: %s", c == 0 ? "off" : c == 1 ? "Hey Muse" : "Hey Puff");
}
bool wake_enabled(void) { return wake_choice() != 0; }
bool wake_puffs_available(void) { return mww_ready(); }

void wake_arm(bool on)
{
    if (!s_wd) return;
    if (on != atomic_load(&s_armed)) ESP_LOGI(TAG, "%s", on ? "listening for the word" : "not listening");
    if (on && !atomic_load(&s_armed)) atomic_store(&s_flush, true);   // drop stale audio
    atomic_store(&s_armed, on);
}

void wake_feed(const int16_t *samples, size_t n)
{
    if (s_sb && atomic_load(&s_armed)) xStreamBufferSend(s_sb, samples, n * sizeof(int16_t), 0);
}

// How loud the last second was: the loudest quarter second, in dBFS. A wake
// from across the house (owner, 10 Dec: "hey Mark" to the dog, a room away)
// is much quieter than someone talking to the keychain, so a wake word heard
// quieter than WAKE_MIN_DBFS is let go. Every wake logs its level, to tune it.
#define WAKE_MIN_DBFS (-50.0f)
#define LEVEL_CHUNKS 32            // ~1 s of 32 ms chunks
static float s_energy[LEVEL_CHUNKS];
static int s_energy_i;
static float recent_dbfs(void)
{
    const int win = 8;             // 256 ms
    float best = 0;
    for (int st = 0; st < LEVEL_CHUNKS; st++) {
        float e = 0;
        for (int k = 0; k < win; k++) e += s_energy[(st + k) % LEVEL_CHUNKS];
        if (e > best) best = e;
    }
    best /= win;
    return best > 0 ? 10.0f * log10f(best / (32768.0f * 32768.0f)) : -120.0f;
}

static void wake_task(void *arg)
{
    const size_t bytes = s_chunk * sizeof(int16_t);
    int16_t *buf = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL);
    assert(buf);
    size_t got = 0;
    for (;;) {
        got += xStreamBufferReceive(s_sb, (uint8_t *)buf + got, bytes - got, pdMS_TO_TICKS(200));
        if (atomic_exchange(&s_flush, false)) {
            got = 0;
            s_wn->clean(s_wd);
            mww_reset();
            continue;
        }
        if (got < bytes) continue;
        got = 0;
        if (!atomic_load(&s_armed)) continue;
        // its cost, logged once a minute while it listens: time per 32 ms chunk
        static int64_t t_sum, t_max, t_log;
        static int t_n;
        bool puffs = wake_choice() == 2;
        {
            float e = 0;
            for (size_t i = 0; i < s_chunk; i++) e += (float)buf[i] * buf[i];
            s_energy[s_energy_i] = e / s_chunk;
            s_energy_i = (s_energy_i + 1) % LEVEL_CHUNKS;
        }
        int64_t t0 = esp_timer_get_time();
        bool heard = puffs ? mww_feed(buf, s_chunk) : s_wn->detect(s_wd, buf) == WAKENET_DETECTED;
        int64_t dt = esp_timer_get_time() - t0;
        t_sum += dt; t_n++; if (dt > t_max) t_max = dt;
        if (t0 - t_log > 60000000) {
            if (t_log) ESP_LOGI(TAG, "%s: listening costs %.1f ms per %d ms of sound (%.0f%% of a core), longest %.1f ms%s",
                                puffs ? "Hey Puff" : "Hey Muse",
                                t_sum / 1000.0 / t_n, s_chunk * 1000 / CONFIG_PUFFS_SAMPLE_RATE,
                                100.0 * t_sum / t_n / (s_chunk * 1e6 / CONFIG_PUFFS_SAMPLE_RATE), t_max / 1000.0, "");
            if (t_log && puffs) ESP_LOGI(TAG, "Hey Puff: highest score this minute %d of 255 (wakes above %d)",
                                         mww_last_peak(), (int)(mww_cutoff() * 255));
            t_log = t0; t_sum = t_max = 0; t_n = 0;
        }
        if (heard) {
            float lvl = recent_dbfs();
            if (lvl < WAKE_MIN_DBFS) {
                ESP_LOGI(TAG, "heard \"%s\" but only at %.0f dBFS (needs %.0f): too far away, ignored",
                         puffs ? "Hey Puff" : s_word, lvl, WAKE_MIN_DBFS);
                storage_event("wake: ignored a quiet \"%s\" at %.0f dBFS", puffs ? "Hey Puff" : s_word, lvl);
                s_wn->clean(s_wd);
                mww_reset();
                continue;
            }
            ESP_LOGI(TAG, "heard \"%s\" at %.0f dBFS", puffs ? "Hey Puff" : s_word, lvl);
            storage_event("wake: heard \"%s\" at %.0f dBFS", puffs ? "Hey Puff" : s_word, lvl);
            atomic_store(&s_armed, false);   // main re-arms once the ask is over
            app_post(EV_WAKE_WORD, 0);
        }
    }
}

// A guard against a crash loop: a flag in flash is set while the model is set
// up and cleared once it's running. If the keychain restarts with it still
// set, the last setup crashed, so this boot skips the wake word.
static bool guard(int set)   // set: 1 on, 0 off, -1 read
{
    nvs_handle_t h;
    uint8_t v = 0;
    esp_err_t e = nvs_open("puffs", set < 0 ? NVS_READONLY : NVS_READWRITE, &h);
    if (e != ESP_OK) { ESP_LOGW(TAG, "crash guard: can't open settings (%s)", esp_err_to_name(e)); return false; }
    if (set < 0) nvs_get_u8(h, "wake_setup", &v);
    else {
        e = nvs_set_u8(h, "wake_setup", (uint8_t)set);
        if (e == ESP_OK) e = nvs_commit(h);
        if (e != ESP_OK) ESP_LOGW(TAG, "crash guard: can't save (%s)", esp_err_to_name(e));
    }
    nvs_close(h);
    return v;
}

static esp_err_t wake_setup(void);
esp_err_t wake_start(void)
{
    // only a real crash counts (panic, watchdog, brownout): a reset from the
    // USB cable or a flash mid-setup isn't the setup's fault
    esp_reset_reason_t why = esp_reset_reason();
    bool crashed = why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT ||
                   why == ESP_RST_WDT || why == ESP_RST_BROWNOUT;
    if (guard(-1) && !crashed) guard(0);
    if (guard(-1)) {
        guard(0);
        ESP_LOGE(TAG, "the wake word's setup crashed last time: skipped this boot");
        return ESP_FAIL;
    }
    guard(1);
    s_to_psram = xTaskGetCurrentTaskHandle();
    esp_err_t e = wake_setup();
    s_to_psram = NULL;
    guard(0);
    return e;
}

static esp_err_t wake_setup(void)
{
    srmodel_list_t *models = esp_srmodel_init("model");
    char *name = models ? esp_srmodel_filter(models, ESP_WN_PREFIX, NULL) : NULL;
    if (!name) {
        ESP_LOGE(TAG, "no wake word model in the \"model\" partition (pick one in menuconfig)");
        return ESP_ERR_NOT_FOUND;
    }
    s_wn = esp_wn_handle_from_name(name);
    s_wd = s_wn ? s_wn->create(name, DET_MODE_95) : NULL;
    s_to_psram = NULL;   // the model is set up; task control blocks must stay internal
    if (!s_wd) return ESP_FAIL;
    if (s_wn->get_samp_rate(s_wd) != CONFIG_PUFFS_SAMPLE_RATE) {
        ESP_LOGE(TAG, "model wants %d Hz, mics run at %d", s_wn->get_samp_rate(s_wd), CONFIG_PUFFS_SAMPLE_RATE);
        s_wn->destroy(s_wd);
        s_wd = NULL;
        return ESP_ERR_INVALID_STATE;
    }
    s_chunk = s_wn->get_samp_chunksize(s_wd);
    char *w = esp_wn_wakeword_from_name(name);
    snprintf(s_word, sizeof(s_word), "%s", w ? w : name);
    // half a second of slack so a busy moment never stalls the mics
    s_sb = xStreamBufferCreateWithCaps(CONFIG_PUFFS_SAMPLE_RATE, s_chunk * sizeof(int16_t),
                                       MALLOC_CAP_SPIRAM);
    if (!s_sb) return ESP_ERR_NO_MEM;
    // the 8 KB stack lives in PSRAM: internal RAM is what Wi-Fi and audio need. On core 1
    // (CONFIG_PUFFS_WAKE_CORE, 16 Dec) under capture (10), over the pal's player (4)
    if (xTaskCreatePinnedToCoreWithCaps(wake_task, "wake", 8192, NULL, 5, NULL, CONFIG_PUFFS_WAKE_CORE, MALLOC_CAP_SPIRAM) != pdPASS)
        return ESP_ERR_NO_MEM;
    ESP_LOGI(TAG, "wake word \"%s\" (%s), %d-sample chunks", s_word, name, s_chunk);
    mww_load("/sdcard/puffs/wake");   // "Hey Puffs", if its model is on the card
    return ESP_OK;
}

#else   // wake word turned off in menuconfig

esp_err_t wake_start(void) { return ESP_ERR_NOT_SUPPORTED; }
bool wake_enabled(void) { return false; }
int wake_choice(void) { return 0; }
void wake_set_choice(int c) { (void)c; }
bool wake_puffs_available(void) { return false; }
bool wake_available(void) { return false; }
void wake_arm(bool on) { (void)on; }
const char *wake_word(void) { return ""; }
void wake_feed(const int16_t *samples, size_t n) { (void)samples; (void)n; }

#endif
