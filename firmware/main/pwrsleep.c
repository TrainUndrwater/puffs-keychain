// pwrsleep.c: Battery saving: deep sleep when it's on battery and nobody is using it.
// (the header, pwrsleep.h, describes how it is used)
#include "pwrsleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/rtc_io.h"
#include "esp_sleep.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "app.h"
#include "audio.h"
#include "board.h"
#include "motion.h"
#include "power.h"

static const char *TAG = "sleep";

#define PIN_BOOT   GPIO_NUM_0    // low while pressed
#define PIN_TOUCH  GPIO_NUM_11   // CST9217 INT, low on touch
#define PIN_IMU    GPIO_NUM_21   // QMI8658 INT2, high on motion / tap
#ifdef CONFIG_PUFFS_USB_CHECK_MIN
#define USB_CHECK_MIN CONFIG_PUFFS_USB_CHECK_MIN
#else
#define USB_CHECK_MIN 5
#endif

RTC_DATA_ATTR static uint32_t s_sleeps;   // survives deep sleep, for the log

static void arm_and_sleep(void)
{
    // BOOT and touch share ext1 (any pin low); the IMU (active high) gets ext0.
    const uint64_t low_pins = (1ULL << PIN_BOOT) | (1ULL << PIN_TOUCH);
    rtc_gpio_pullup_en(PIN_BOOT);
    rtc_gpio_pullup_en(PIN_TOUCH);
    rtc_gpio_pulldown_en(PIN_IMU);
    esp_sleep_enable_ext1_wakeup_io(low_pins, ESP_EXT1_WAKEUP_ANY_LOW);
    esp_sleep_enable_ext0_wakeup(PIN_IMU, 1);
    if (USB_CHECK_MIN > 0) esp_sleep_enable_timer_wakeup((uint64_t)USB_CHECK_MIN * 60 * 1000000ULL);
    s_sleeps++;
    esp_deep_sleep_start();
}

wake_reason_t pwrsleep_boot(void)
{
    wake_reason_t why = WAKE_POWER_ON;
    switch (esp_sleep_get_wakeup_cause()) {
    case ESP_SLEEP_WAKEUP_EXT1:  why = WAKE_BUTTON_OR_TAP; break;
    case ESP_SLEEP_WAKEUP_EXT0:  why = WAKE_MOTION; break;
    case ESP_SLEEP_WAKEUP_TIMER: why = WAKE_TIMER; break;
    default: break;
    }
    // the wake pins are RTC IOs after a deep-sleep wake: hand them back
    rtc_gpio_deinit(PIN_BOOT);
    rtc_gpio_deinit(PIN_TOUCH);
    rtc_gpio_deinit(PIN_IMU);
    if (why == WAKE_TIMER) {
        power_status_t p = power_read();
        if (p.ok && !p.usb) arm_and_sleep();   // still on battery: back to sleep
        ESP_LOGI(TAG, "USB power arrived while asleep: staying up");
    } else if (why != WAKE_POWER_ON) {
        ESP_LOGI(TAG, "woke from deep sleep #%lu (%s)", (unsigned long)s_sleeps,
                 why == WAKE_MOTION ? "motion" : "button or tap");
    }
    return why;
}

void pwrsleep_now(void)
{
    ESP_LOGI(TAG, "on battery and idle: deep sleep");
    audio_power_down();          // closes any open recording, mics and speaker off
    esp_wifi_stop();             // fine if Wi-Fi was never started
    board_display_sleep();       // panel off and into its own sleep mode
    motion_prepare_sleep();      // wake on a real pick-up, not every sway
    vTaskDelay(pdMS_TO_TICKS(50));
    arm_and_sleep();
}
