// buttons.c: BOOT button (GPIO0) and PWR button (via TCA9554 P4).
// (the header, buttons.h, describes how it is used)
#include "buttons.h"
#include "test.h"
#include "app.h"
#include "pwrsleep.h"
#include "hw_volume.h"
#include "esp_timer.h"
#define LIGHT_POLL_MS 150
#include "board.h"
#include "buttons_mark_logic.h"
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

// The talk button and the rest button (17 Dec: the top button, PWR, talks).
// "boot" below means the talk button and "pwr" the rest button, whichever they are.
#ifdef CONFIG_PUFFS_SWAP_BUTTONS
#define TALK_DOWN() buttons_pwr_down()    // on the I/O expander: read every 20 ms, like BOOT was
#define REST_DOWN() buttons_boot_down()
#define REST_DIV    1
#else
#define TALK_DOWN() buttons_boot_down()
#define REST_DOWN() buttons_pwr_down()
#define REST_DIV    3                     // the expander is on I2C: every 60 ms is enough to rest
#endif

// Force's Teach (29 Dec): BOOT, the lower button, only marks a moment: its time taken in the interrupt, and none
// of its presses, nor the one still down as Teach ends, reaches the volume or the rest logic below
static mark_t s_mark;
static volatile bool s_mark_on;
static portMUX_TYPE s_mark_mux = portMUX_INITIALIZER_UNLOCKED;
static void mark_isr(void *arg)
{
    (void)arg;
    portENTER_CRITICAL_ISR(&s_mark_mux);
    mark_edge(&s_mark, gpio_get_level(PIN_BOOT_BUTTON) == 0, esp_timer_get_time());
    portEXIT_CRITICAL_ISR(&s_mark_mux);
}
bool buttons_mark(bool on)
{
    if (on == s_mark_on) return true;
    if (!on) {
        gpio_intr_disable(PIN_BOOT_BUTTON);
        gpio_isr_handler_remove(PIN_BOOT_BUTTON);
        gpio_set_intr_type(PIN_BOOT_BUTTON, GPIO_INTR_DISABLE);
        s_mark_on = false;                // (the task lets go of it once it's up)
        return true;
    }
    s_mark = (mark_t){ 0 };
    s_mark_on = true;
    gpio_install_isr_service(0);          // already installed is fine
    if (gpio_set_intr_type(PIN_BOOT_BUTTON, GPIO_INTR_ANYEDGE) == ESP_OK && gpio_isr_handler_add(PIN_BOOT_BUTTON, mark_isr, NULL) == ESP_OK
        && gpio_intr_enable(PIN_BOOT_BUTTON) == ESP_OK) return true;
    gpio_isr_handler_remove(PIN_BOOT_BUTTON);
    s_mark_on = false;
    return false;
}
unsigned buttons_marks(int64_t *at_us)
{
    portENTER_CRITICAL(&s_mark_mux);
    unsigned n = s_mark.n;
    if (at_us) *at_us = s_mark.at;
    portEXIT_CRITICAL(&s_mark_mux);
    return n;
}

static TaskHandle_t s_task;
void buttons_poke(void) { if (s_task) xTaskNotifyGive(s_task); }

static void buttons_task(void *arg)
{
    s_task = xTaskGetCurrentTaskHandle();
    bool boot_prev = false, pwr_prev = false, long_sent = false;
    int boot_ms = 0, up_ms = 0;   // up_ms: how long the talk button has been let go (debounce)
    int pwr_div = 0;
    // Messages' volume (hw_volume.h): a press that begins with Messages on top steps the volume and is
    // hidden from the talk and rest logic below; any other press is exactly as before
    hwvol_t mv = { 0 };
    bool talk_held = false, rest_raw = false, marking = false;
#ifdef CONFIG_PUFFS_SWAP_BUTTONS
    // the press that turned it on (PWR, held for the power chip) is not a question: wait for the let-go
    for (int i = 0; i < 500 && TALK_DOWN(); i++) vTaskDelay(pdMS_TO_TICKS(POLL_MS));
#endif
    for (;;) {
        bool raw = TALK_DOWN() || test_boot_down();   // (a press from the Mac's tests)
        // The switch bounces: one press read as press, let go, press within
        // ~60-90 ms, so listening started and at once cancelled (start then
        // end chime, 10 Dec). A let-go counts only after 80 ms up.
        if (raw) up_ms = 0;
        else if (up_ms < 1000) up_ms += POLL_MS;
        talk_held = raw || (talk_held && up_ms < 80);
        if (++pwr_div >= REST_DIV) {   // the rest button, read every REST_DIV looks
            pwr_div = 0;
            bool pwr = REST_DOWN();
            marking = s_mark_on || (marking && pwr);   // a mark is nothing else, also when Teach ended with it down
            rest_raw = pwr && !marking;
        }
        bool talk_pass, rest_pass;
        {
            mv_act_t ta, ra;
            bool starts = (talk_held && !mv.top.prev) || (rest_raw && !mv.bot.prev);   // only a new press asks where it is
            hwvol_poll(&mv, talk_held, rest_raw, starts && hw_volume_here(), esp_timer_get_time() / 1000, &ta, &ra,
                        &talk_pass, &rest_pass);
            mv_act_t acts[2] = { ta, ra };
            for (int i = 0; i < 2; i++)
                if (acts[i] != MV_NONE)
                    app_post(EV_HW_VOL, acts[i] == MV_UP ? HWVOL_EV_UP : acts[i] == MV_DOWN ? HWVOL_EV_DOWN
                                         : acts[i] == MV_UNDO ? HWVOL_EV_UNDO : HWVOL_EV_DONE);
        }
        bool boot = talk_held && talk_pass;
        if (boot) {
            boot_ms += POLL_MS;
#if CONFIG_PUFFS_MILESTONE >= 5
            // Milestone 5: the press itself starts listening; a pause ends it.
            // Releasing, holding or pressing again does nothing (9 Dec).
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

        // the rest button: a press and let-go is EV_BTN_PWR
        bool rest = rest_raw && rest_pass;
        if (pwr_prev && !rest) app_post(EV_BTN_PWR, 0);
        pwr_prev = rest;
        // the light dot (pwrsleep.h): the talk button's expander looked at 7 times a second, each look wakes the chip;
        // the rest button wakes it by itself and pokes this task
        if (pwrsleep_light_on() && !talk_held && !rest_raw) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(LIGHT_POLL_MS));
        else vTaskDelay(pdMS_TO_TICKS(POLL_MS));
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
    // 4 KB, in PSRAM (30 Dec: 656 bytes left of 3 KB). No buffer here is big: the deepest path is a failed read of the
    // expander (PWR, every 20 ms), whose ESP_LOGE runs vfprintf (800 bytes in one frame) on this stack
    if (xTaskCreateWithCaps(buttons_task, "buttons", 4096, NULL, 5, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(TAG, "task create failed");
        return ESP_FAIL;
    }
    return ESP_OK;
}
