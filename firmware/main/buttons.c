// buttons.c: BOOT button (GPIO0) and PWR button (via TCA9554 P4).
// (the header, buttons.h, describes how it is used)
#include "buttons.h"
#include "test.h"
#include "app.h"
#include "board.h"
#include "driver/gpio.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#define POLL_MS       20
#define LONG_PRESS_MS 1500
// Milestone 5: holding BOOT is push-to-talk instead of "show status"
#if CONFIG_PUFFS_MILESTONE >= 5
#define HOLD_MS CONFIG_PUFFS_TALK_HOLD_MS
#define HOLD_EVENT EV_PTT_START
#else
#define HOLD_MS LONG_PRESS_MS
#define HOLD_EVENT EV_BTN_NOTE    // before milestone 5 a long press is just a press
#endif

static const char *TAG = "buttons";

bool buttons_boot_down(void)
{
    return gpio_get_level(PIN_BOOT_BUTTON) == 0;
}

bool buttons_pwr_down(void)
{
    esp_io_expander_handle_t ex = board_expander();
    if (!ex) return false;
    uint32_t levels = 0;
    if (esp_io_expander_get_level(ex, EXIO_PWR_BUTTON, &levels) != ESP_OK) return false;
    return (levels & EXIO_PWR_BUTTON) != 0;
}

static void buttons_task(void *arg)
{
    bool boot_prev = false, pwr_prev = false, long_sent = false;
    int boot_ms = 0, up_ms = 0;   // up_ms: how long BOOT has been let go (debounce)
    int pwr_div = 0;
    for (;;) {
        bool raw = buttons_boot_down() || test_boot_down();   // (a press from the Mac's tests)
        // The switch bounces: one press read as press, let go, press within
        // ~60-90 ms, so listening started and at once cancelled (start then
        // end chime, 10 Dec). A let-go counts only after 80 ms up.
        if (raw) up_ms = 0;
        else if (up_ms < 1000) up_ms += POLL_MS;
        bool boot = raw || (boot_prev && up_ms < 80);
        if (boot) {
            boot_ms += POLL_MS;
#if CONFIG_PUFFS_MILESTONE >= 5
            // Milestone 5: the press itself starts listening; a pause ends it.
            // Releasing, holding or pressing again does nothing (owner, 9 Dec).
            if (!long_sent && boot_ms >= 40) {
                long_sent = true;
                app_post(EV_PTT_START, 3);
            }
#else
            if (!long_sent && boot_ms >= HOLD_MS) {
                long_sent = true;
                app_post(HOLD_EVENT, 0);   // fires once, while still held
            }
#endif
        } else if (boot_prev) {
            if (!long_sent && boot_ms >= 40) app_post(EV_BTN_NOTE, 0);   // (milestone 5 never gets here unsent)
            if (long_sent && HOLD_EVENT == EV_PTT_START && CONFIG_PUFFS_MILESTONE < 5) app_post(EV_PTT_END, 0);
            boot_ms = 0;
            long_sent = false;
        }
        boot_prev = boot;

        // The expander is on I2C; poll it less often (every 60 ms).
        if (++pwr_div >= 3) {
            pwr_div = 0;
            bool pwr = buttons_pwr_down();
            if (pwr_prev && !pwr) app_post(EV_BTN_PWR, 0);
            pwr_prev = pwr;
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}

esp_err_t buttons_start(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_BOOT_BUTTON,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,   // board has an external pull-up too
    };
    gpio_config(&io);
    if (xTaskCreateWithCaps(buttons_task, "buttons", 3072, NULL, 5, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(TAG, "task create failed");
        return ESP_FAIL;
    }
    return ESP_OK;
}
