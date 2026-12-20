// pwrsleep.c: Battery saving: deep sleep when it's on battery and nobody is using it.
// (the header, pwrsleep.h, describes how it is used)
#include "pwrsleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/rtc_io.h"
#include "driver/gpio.h"
#include "soc/gpio_struct.h"
#include "esp_timer.h"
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

// ---------------------------------------------------------------- the green dot's naps
// Owner, 20 Dec 8:36 AM: in the green dot the processor should do nothing but watch the
// accelerometer and come up for the 5-minute Wi-Fi check. Last night the dot drained ~10 %/h
// with Wi-Fi off: the chip ran at 240 MHz doing nothing. Light sleep stops both cores and their
// clocks; RAM, PSRAM and every task stay as they are, and the panel keeps showing the dot from its
// own memory. A pick-up (IMU INT2 high), a touch (INT low) or the rest button (GPIO0 low) wakes
// it at once; the timer brings it up for the main loop's own jobs (power read, log tick, camera
// check). The top (talk) button sits on the I/O expander, which can't wake the chip: it's seen at
// the next timer wake, or at once when the press moves the keychain.
static const gpio_num_t s_nap_pin[3] = { PIN_BOOT, PIN_TOUCH, PIN_IMU };
static const gpio_int_type_t s_nap_level[3] = { GPIO_INTR_LOW_LEVEL, GPIO_INTR_LOW_LEVEL, GPIO_INTR_HIGH_LEVEL };
static uint32_t s_nap_ms_total;

nap_wake_t pwrsleep_nap(int max_ms)
{
    if (max_ms < 50) return NAP_NONE;
    // already asking (held, touched or moving): no nap
    if (gpio_get_level(PIN_BOOT) == 0 || gpio_get_level(PIN_TOUCH) == 0 || gpio_get_level(PIN_IMU) == 1) return NAP_NONE;
    uint32_t type[3], ena[3];
    for (int i = 0; i < 3; i++) {
        gpio_num_t p = s_nap_pin[i];
        type[i] = GPIO.pin[p].int_type;   // as the drivers set them; put back exactly after
        ena[i] = GPIO.pin[p].int_ena;
        gpio_intr_disable(p);             // no level-interrupt storm into their handlers on the way back
        gpio_wakeup_enable(p, s_nap_level[i]);
    }
    esp_sleep_enable_gpio_wakeup();
    esp_sleep_enable_timer_wakeup((uint64_t)max_ms * 1000ULL);
    // The S3's default isolates every pin while asleep (an ESD workaround): the panel's QSPI and
    // reset lines would float under the dot. Keep them driven as they are. Only naps light-sleep,
    // so once is enough (it logs and walks every pin; deep sleep sets its pins itself).
    static bool pins_kept;
    if (!pins_kept) { esp_sleep_enable_gpio_switch(false); pins_kept = true; }
    int64_t t0 = esp_timer_get_time();
    esp_err_t e = esp_light_sleep_start();
    int64_t slept = esp_timer_get_time() - t0;
    esp_sleep_wakeup_cause_t c = esp_sleep_get_wakeup_cause();
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);   // deep sleep arms its own
    for (int i = 0; i < 3; i++) {
        gpio_num_t p = s_nap_pin[i];
        gpio_wakeup_disable(p);
        GPIO.pin[p].int_type = type[i];
        GPIO.pin[p].int_ena = ena[i];
    }
    if (e != ESP_OK) return NAP_NONE;
    s_nap_ms_total += (uint32_t)(slept / 1000);
    if (c == ESP_SLEEP_WAKEUP_TIMER) return NAP_TIMER;
    if (gpio_get_level(PIN_IMU) == 1) { motion_kick(); return NAP_MOTION; }   // its edge came while asleep
    return NAP_PIN;
}

uint32_t pwrsleep_nap_ms(void) { return s_nap_ms_total; }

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
