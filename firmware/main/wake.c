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
#include "esp_log.h"
#include "esp_wn_iface.h"
#include "esp_wn_models.h"
#include "model_path.h"
#include "app.h"

static const char *TAG = "wake";
static const esp_wn_iface_t *s_wn;
static model_iface_data_t *s_wd;
static StreamBufferHandle_t s_sb;
static atomic_bool s_armed, s_flush;
static int s_chunk;              // samples per detect() call (30 ms)
static char s_word[48];

bool wake_available(void) { return s_wd != NULL; }
const char *wake_word(void) { return s_word; }

void wake_arm(bool on)
{
    if (!s_wd) return;
    if (on && !atomic_load(&s_armed)) atomic_store(&s_flush, true);   // drop stale audio
    atomic_store(&s_armed, on);
}

void wake_feed(const int16_t *samples, size_t n)
{
    if (s_sb && atomic_load(&s_armed)) xStreamBufferSend(s_sb, samples, n * sizeof(int16_t), 0);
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
            continue;
        }
        if (got < bytes) continue;
        got = 0;
        if (!atomic_load(&s_armed)) continue;
        if (s_wn->detect(s_wd, buf) == WAKENET_DETECTED) {
            ESP_LOGI(TAG, "heard \"%s\"", s_word);
            atomic_store(&s_armed, false);   // main re-arms once the ask is over
            app_post(EV_WAKE_WORD, 0);
        }
    }
}

esp_err_t wake_start(void)
{
    srmodel_list_t *models = esp_srmodel_init("model");
    char *name = models ? esp_srmodel_filter(models, ESP_WN_PREFIX, NULL) : NULL;
    if (!name) {
        ESP_LOGE(TAG, "no wake word model in the \"model\" partition (pick one in menuconfig)");
        return ESP_ERR_NOT_FOUND;
    }
    s_wn = esp_wn_handle_from_name(name);
    s_wd = s_wn ? s_wn->create(name, DET_MODE_95) : NULL;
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
    // the 8 KB stack lives in PSRAM: internal RAM is what Wi-Fi and audio need
    if (xTaskCreatePinnedToCoreWithCaps(wake_task, "wake", 8192, NULL, 5, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS)
        return ESP_ERR_NO_MEM;
    ESP_LOGI(TAG, "wake word \"%s\" (%s), %d-sample chunks", s_word, name, s_chunk);
    return ESP_OK;
}

#else   // wake word turned off in menuconfig

esp_err_t wake_start(void) { return ESP_ERR_NOT_SUPPORTED; }
bool wake_available(void) { return false; }
void wake_arm(bool on) { (void)on; }
const char *wake_word(void) { return ""; }
void wake_feed(const int16_t *samples, size_t n) { (void)samples; (void)n; }

#endif
