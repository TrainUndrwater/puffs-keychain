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
#include "esp_heap_caps.h"
#include "esp_wifi.h"
#include "esp_pm.h"
#include "freertos/semphr.h"
#include "esp_lv_adapter.h"
#include "app.h"
#include "audio.h"
#include "board.h"
#include "buttons.h"
#include "motion.h"
#include "wake_touch_logic.h"
#include "power.h"
#include "remind.h"
#include "remind_logic.h"
#include "sprites.h"
#include "use_log.h"
#include "wallclock.h"
#include <time.h>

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
RTC_DATA_ATTR static int64_t s_due;       // the next reminder (remind_next), 0: none. Kept through the looks for USB power

static void arm_and_sleep(void)
{
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);   // deep sleep arms its own
    // BOOT and touch share ext1 (any pin low); the IMU (active high) gets ext0.
    const uint64_t low_pins = (1ULL << PIN_BOOT) | (1ULL << PIN_TOUCH);
    rtc_gpio_pullup_en(PIN_BOOT);
    rtc_gpio_pullup_en(PIN_TOUCH);
    rtc_gpio_pulldown_en(PIN_IMU);
    esp_sleep_enable_ext1_wakeup_io(low_pins, ESP_EXT1_WAKEUP_ANY_LOW);
    esp_sleep_enable_ext0_wakeup(PIN_IMU, 1);
    const int64_t s = rl_deep_s(s_due, time(NULL), USB_CHECK_MIN * 60);   // or just before the next reminder
    if (s > 0) esp_sleep_enable_timer_wakeup((uint64_t)s * 1000000ULL);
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
        // the chip's own clock drifts in hours of deep sleep: near the time, the clock chip's is read
        if (s_due && s_due - time(NULL) < 30 * 60) wallclock_init();
        const bool up = rl_deep_up(s_due, time(NULL));
        if (p.ok && !p.usb && !up) arm_and_sleep();   // still on battery: back to sleep
        ESP_LOGI(TAG, "%s: staying up", up ? "a reminder is due" : "USB power arrived while asleep");
    } else if (why != WAKE_POWER_ON) {
        ESP_LOGI(TAG, "woke from deep sleep #%lu (%s)", (unsigned long)s_sleeps,
                 why == WAKE_MOTION ? "motion" : "button or tap");
    }
    return why;
}

// ---------------------------------------------------------------- the green dot's naps
// 20 Dec: in the green dot the processor should do nothing but watch the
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

static void keep_pins(void)
{
    static bool kept;
    if (!kept) { esp_sleep_enable_gpio_switch(false); kept = true; }
}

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
    keep_pins();
    int64_t t0 = esp_timer_get_time();
    esp_err_t e = esp_light_sleep_start();
    int64_t slept = esp_timer_get_time() - t0;
    esp_sleep_wakeup_cause_t c = esp_sleep_get_wakeup_cause();
    // only the nap's own two: Wi-Fi armed its wake-up once, at its start, and the light dot needs it
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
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
    return gpio_get_level(PIN_BOOT) == 0 ? NAP_PIN : NAP_TOUCH;   // (its pulse may be over by now)
}

uint32_t pwrsleep_nap_ms(void) { return s_nap_ms_total; }

// ---------------------------------------------------------------- the dot by day: Wi-Fi on, lightly
static volatile bool s_light, s_light_pin, s_light_moved, s_light_touch;
static int64_t s_light_at;
static SemaphoreHandle_t s_light_sem;
static uint32_t s_light_type[3], s_light_ena[3];
static volatile uint32_t s_light_sleeps;

// From the idle task as the chip comes up, inside its critical section: no waiting, no logging.
static esp_err_t light_woke(int64_t slept_us, void *arg)
{
    if (!s_light) return ESP_OK;
    static int64_t us;
    us += slept_us;
    s_nap_ms_total += (uint32_t)(us / 1000);
    us %= 1000;
    s_light_sleeps++;
    const bool button = gpio_get_level(PIN_BOOT) == 0, moved = gpio_get_level(PIN_IMU) == 1;
    const bool touch = esp_timer_get_time() - s_light_at > WT_DEAF_US &&
                       wt_woke(gpio_get_level(PIN_TOUCH) == 0, GPIO.status & BIT(PIN_TOUCH), esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_GPIO), button, moved);
    GPIO.status_w1tc = BIT(PIN_TOUCH);
    if (touch) s_light_touch = true;
    const bool pressed = button || touch;
    if ((pressed && !s_light_pin) || (moved && !s_light_moved)) {   // each told once: a line held low or high can't spin the loop
        if (pressed) s_light_pin = true;
        if (moved) s_light_moved = true;
        BaseType_t woke = pdFALSE;
        xSemaphoreGiveFromISR(s_light_sem, &woke);   // the next tick switches to the main loop
    }
    return ESP_OK;
}

static unsigned s_exit_free, s_exit_blk;   // KB, taken as the dot lets go (no logging there: see main.c)
bool pwrsleep_light(bool on)
{
    if (on == s_light) return true;
    if (!on) {
        s_exit_free = (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024);
        s_exit_blk = (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024);
        esp_pm_config_t pm = { .max_freq_mhz = 240, .min_freq_mhz = 240, .light_sleep_enable = false };
        esp_pm_configure(&pm);
        s_light = false;
        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
        for (int i = 0; i < 3; i++) {
            gpio_num_t p = s_nap_pin[i];
            gpio_wakeup_disable(p);
            GPIO.pin[p].int_type = s_light_type[i];
            GPIO.pin[p].int_ena = s_light_ena[i];
        }
        esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
        esp_lv_adapter_resume();
        if (gpio_get_level(PIN_IMU) == 1) motion_kick();   // its edge came while asleep
        buttons_poke();
        audio_poke();
        sprites_poke();
        return true;
    }
    if (gpio_get_level(PIN_BOOT) == 0 || gpio_get_level(PIN_TOUCH) == 0 || gpio_get_level(PIN_IMU) == 1) return false;
    if (!s_light_sem) {
        s_light_sem = xSemaphoreCreateBinary();
        esp_pm_sleep_cbs_register_config_t cb = { .exit_cb = light_woke };
        if (!s_light_sem || esp_pm_light_sleep_register_cbs(&cb) != ESP_OK) {
            use_log("light dot: no wake callback");
            return false;
        }
    }
    if (esp_lv_adapter_pause(200) != ESP_OK) return false;   // no frame in flight, and no 1 ms LVGL tick
    keep_pins();
    for (int i = 0; i < 3; i++) {
        gpio_num_t p = s_nap_pin[i];
        s_light_type[i] = GPIO.pin[p].int_type;
        s_light_ena[i] = GPIO.pin[p].int_ena;
        gpio_intr_disable(p);
        gpio_wakeup_enable(p, s_nap_level[i]);
    }
    esp_sleep_enable_gpio_wakeup();
    esp_wifi_set_ps(WIFI_PS_MAX_MODEM);   // every 3rd beacon (sync.c listen_interval): ~0.3 s behind
    s_light_pin = s_light_moved = false;
    s_light_at = esp_timer_get_time();
    GPIO.status_w1tc = BIT(PIN_TOUCH);
    xSemaphoreTake(s_light_sem, 0);
    s_light = true;
    esp_pm_config_t pm = { .max_freq_mhz = 240, .min_freq_mhz = 80, .light_sleep_enable = true };
    esp_err_t e = esp_pm_configure(&pm);
    if (e != ESP_OK) {
        use_log("light dot: couldn't start (%s)", esp_err_to_name(e));
        pwrsleep_light(false);
        return false;
    }
    return true;
}

bool pwrsleep_light_on(void) { return s_light; }
bool pwrsleep_light_pin(void)
{
    if (s_light_moved && !s_light_pin) {   // a jolt: the motion task looks, and posts a raise if it was one. Carried about, the dot stays light
        motion_kick();
        vTaskDelay(pdMS_TO_TICKS(40));
        s_light_moved = false;
    }
    return s_light_pin;
}
bool pwrsleep_light_touch(void) { const bool t = s_light_touch; if (t) s_light_touch = false; return t; }
uint32_t pwrsleep_light_sleeps(void) { return s_light_sleeps; }
void pwrsleep_exit_ram(unsigned *free_kb, unsigned *blk_kb) { *free_kb = s_exit_free; *blk_kb = s_exit_blk; }
void pwrsleep_light_wait(int ms) { if (s_light_sem) xSemaphoreTake(s_light_sem, pdMS_TO_TICKS(ms)); }
void pwrsleep_light_poke(void) { if (s_light) xSemaphoreGive(s_light_sem); }

void pwrsleep_now(void)
{
    pwrsleep_light(false);
    ESP_LOGI(TAG, "on battery and idle: deep sleep");
    audio_power_down();          // closes any open recording, mics and speaker off
    esp_wifi_stop();             // fine if Wi-Fi was never started
    board_display_sleep();       // panel off and into its own sleep mode
    motion_prepare_sleep();      // wake on a real pick-up, not every sway
    vTaskDelay(pdMS_TO_TICKS(50));
    s_due = remind_next();
    arm_and_sleep();
}
