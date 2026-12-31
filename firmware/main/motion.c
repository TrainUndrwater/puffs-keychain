// motion.c: Motion from the QMI8658: raise to wake, shakes and taps.
// (the header, motion.h, describes how it is used)
#include "motion.h"
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "app.h"
#include "board.h"
#include "esp_timer.h"
#include "motion_carry_logic.h"

static const char *TAG = "motion";
static i2c_master_dev_handle_t s_dev;
static SemaphoreHandle_t s_irq;

// QMI8658A registers (datasheet rev. A)
#define REG_WHO_AM_I  0x00   // reads 0x05
#define REG_CTRL1     0x02   // bit 6 auto-increment, bit 4 INT2 output on
#define REG_CTRL2     0x03   // accel full scale [6:4], data rate [3:0]
#define REG_CTRL3     0x04   // gyro full scale [6:4], data rate [3:0]
#define REG_CTRL7     0x08   // bit 5 keep data-ready off INT2, bit 0 accel on
#define REG_CTRL8     0x09   // engines: bit 7 STATUSINT handshake, bit 1 any-motion, bit 0 tap
#define REG_CTRL9     0x0A   // host commands
#define REG_CAL1_L    0x0B   // CAL1_L..CAL4_H: command parameters
#define REG_STATUSINT 0x2D   // bit 7: command done
#define REG_STATUS1   0x2F   // bit 5 any-motion, bit 1 tap
#define REG_AX_L      0x35   // AX, AY, AZ: little-endian int16
#define REG_TAP       0x59   // bits 1:0: 1 single, 2 double

#define CMD_ACK            0x00
#define CMD_CONFIG_TAP     0x0C
#define CMD_CONFIG_MOTION  0x0E

#define ACC_4G_250HZ  0x15   // +/-4 g, 250 Hz (taps want 200 Hz or more)
#define GYR_128DPS_224HZ 0x35
#define LSB_PER_G     8192.0f
#define PIN_INT2      GPIO_NUM_21
#define ANY_MOTION_AWAKE   3    // 3/32 g: notices small moves
#define ANY_MOTION_ASLEEP  12   // 12/32 g: a real pick-up, not a sway in a pocket

#define POLL_MS          20      // burst sampling, 50 Hz
#define BURST_QUIET_MS   1500    // steady this long: back to sleep on INT2
#define SHAKE_LEVEL      1.0f    // energy for "dizzy"
#define DIZZY_SHAKE_MS   2500    // continuous shaking before dizzy
#define FALL_SHAKE_MS    4000    // ... and before falling over
#define SHAKE_COOLDOWN   3000    // ms between reactions
#define RAISE_ANGLE_DEG  30.0f
#define RAISE_STILL_MS   250

static esp_err_t wr(uint8_t reg, uint8_t val)
{
    uint8_t b[2] = { reg, val };
    return i2c_master_transmit(s_dev, b, 2, 50);
}

static uint8_t rd(uint8_t reg)
{
    uint8_t v = 0;
    i2c_master_transmit_receive(s_dev, &reg, 1, &v, 1, 50);
    return v;
}

// CTRL9 protocol: parameters in CAL1_L..CAL4_H, command, wait for done, ack.
static esp_err_t ctrl9(uint8_t cmd, const uint8_t cal[8])
{
    uint8_t b[9] = { REG_CAL1_L };
    for (int i = 0; i < 8; i++) b[1 + i] = cal[i];
    ESP_RETURN_ON_ERROR(i2c_master_transmit(s_dev, b, sizeof(b), 50), TAG, "cal");
    ESP_RETURN_ON_ERROR(wr(REG_CTRL9, cmd), TAG, "ctrl9");
    for (int i = 0; i < 50 && !(rd(REG_STATUSINT) & 0x80); i++) vTaskDelay(pdMS_TO_TICKS(2));
    return wr(REG_CTRL9, CMD_ACK);
}

static bool read_accel(float g[3])
{
    uint8_t reg = REG_AX_L, raw[6];
    if (i2c_master_transmit_receive(s_dev, &reg, 1, raw, 6, 50) != ESP_OK) return false;
    for (int i = 0; i < 3; i++) g[i] = (int16_t)(raw[2 * i] | raw[2 * i + 1] << 8) / LSB_PER_G;
    return true;
}

static volatile int s_events;   // raises and double-taps posted (the haptic test checks a buzz posts none)
int motion_event_count(void) { return s_events; }

// How much the case shakes over ms: the spread (standard deviation) of |a| in mg, sampled every
// 2 ms. The haptic device test compares a buzz with stillness. -1 if the IMU isn't running.
int motion_vibe_mg(int ms)
{
    if (!s_dev) return -1;
    double sum = 0, sq = 0;
    int n = 0;
    for (int t = 0; t < ms; t += 2) {
        float g[3];
        if (read_accel(g)) {
            double m = sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]) * 1000.0;
            sum += m; sq += m * m; n++;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    if (n < 2) return -1;
    double mean = sum / n, var = sq / n - mean * mean;
    return var > 0 ? (int)(sqrt(var) + 0.5) : 0;
}

bool motion_accel_mg(int16_t mg[3])
{
    float g[3];
    if (!s_dev || !read_accel(g)) return false;
    for (int i = 0; i < 3; i++) mg[i] = (int16_t)(g[i] * 1000.0f);
    return true;
}

int motion_trace(int16_t *mg, int n)
{
    if (!s_dev) return 0;
    for (int i = 0; i < n; i++) {
        float g[3];
        mg[i] = read_accel(g) ? (int16_t)(sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]) * 1000.0f) : (i ? mg[i - 1] : 1000);
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return n;
}

// carried (motion_carry_logic.h): fed from the burst's samples below, read by Wi-Fi roaming (sync.c)
static carry_t s_carry;
static portMUX_TYPE s_carry_mux = portMUX_INITIALIZER_UNLOCKED;
bool motion_carried(int64_t *ended_ms)
{
    portENTER_CRITICAL(&s_carry_mux);
    bool c = carry_now(&s_carry, esp_timer_get_time() / 1000);
    if (ended_ms) *ended_ms = s_carry.ended;
    portEXIT_CRITICAL(&s_carry_mux);
    return c;
}

// Force's Teach: the turn-rate sensor on as well, both 224 times a second (the accelerometer's own 250 goes to that beside it;
// range and engines as they were). Only while Teach runs. Straight from the chip: 1/8192 g, 1/256 degree a second
bool motion_six_on(bool on)
{
    if (!s_dev) return false;
    if (on && wr(REG_CTRL3, GYR_128DPS_224HZ) != ESP_OK) return false;
    return wr(REG_CTRL7, on ? 0x23 : 0x21) == ESP_OK;
}
bool motion_six(int16_t v[6])
{
    uint8_t reg = REG_AX_L, raw[12];
    if (!s_dev || i2c_master_transmit_receive(s_dev, &reg, 1, raw, 12, 50) != ESP_OK) return false;
    for (int i = 0; i < 6; i++) v[i] = (int16_t)(raw[2 * i] | raw[2 * i + 1] << 8);
    return true;
}

static float angle_deg(const float a[3], const float b[3])
{
    float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    float na = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    float nb = sqrtf(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
    if (na < 0.1f || nb < 0.1f) return 0;
    float c = dot / (na * nb);
    if (c > 1) c = 1;
    if (c < -1) c = -1;
    return acosf(c) * 57.2958f;
}

static void IRAM_ATTR on_int2(void *arg)
{
    BaseType_t woke = pdFALSE;
    xSemaphoreGiveFromISR(s_irq, &woke);
    if (woke) portYIELD_FROM_ISR();
}

// Screen rotation (CONFIG_PUFFS_ROTATION) needs nothing here: raise compares
// two gravity directions (an angle, the same in any frame), shake and fall
// use only the size of the jolt, and taps come in on Z, the screen's normal,
// which a turn in the screen's plane leaves alone. Anything added later that
// cares about left/right/up/down in screen terms must turn X/Y to match.

#if CONFIG_PUFFS_AUTO_ROTATE
// Auto-rotate (owner, 16 Dec): once held still and clearly tilted (gravity at least half a g in
// the screen's plane, within 30 degrees of one of its axes), the picture turns so that side is
// down. Lying flat, or held near a diagonal, keeps what it has.
static int s_quarter = -1;
static void orient(const float g[3])
{
    float gx = g[0], gy = g[1], gxy = sqrtf(gx * gx + gy * gy);
    if (gxy < 0.5f) return;
    float a = atan2f(gy, gx) * 57.2958f;           // -180..180
    int q = (int)lroundf(a / 90.0f);               // nearest axis
    if (fabsf(a - q * 90.0f) > 30.0f) return;      // near a diagonal: keep it
    q = ((q % 4) + 4 + CONFIG_PUFFS_ROTATE_OFFSET) % 4;
    if (q == s_quarter) return;
    ESP_LOGI(TAG, "held with gravity at %.0f deg (x %.2f y %.2f z %.2f g): picture to quarter %d", a, gx, gy, g[2], q);
    s_quarter = q;
    board_set_rotation(q);
}
#else
static void orient(const float g[3]) { (void)g; }
#endif

// gravity direction when last at rest; kept through deep sleep so a motion
// wake can tell whether it was picked up
RTC_DATA_ATTR static float s_rest[3] = { 0, 0, 1 };
RTC_DATA_ATTR static bool s_rest_valid;

// After the chip reports motion: sample at 50 Hz until it has been steady
// for a moment, and decide whether that was a raise or a shake.
static void burst(int64_t *clock)
{
    float g[3], slow[3] = { s_rest[0], s_rest[1], s_rest[2] };
    float energy = 0;
    int64_t still_ms = 0, shaking_ms = 0, calm_ms = 0;
    bool raised = false;
    TickType_t t = xTaskGetTickCount();
    for (int64_t start = *clock; *clock - start < 15000; *clock += POLL_MS) {
        vTaskDelayUntil(&t, pdMS_TO_TICKS(POLL_MS));
        if (!read_accel(g)) continue;
        float mag = sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
        portENTER_CRITICAL(&s_carry_mux);   // walking: a run of steps (no extra reads: this burst's own samples)
        carry_sample(&s_carry, (int)(mag * 1000.0f), esp_timer_get_time() / 1000);
        portEXIT_CRITICAL(&s_carry_mux);

        // shake: energy builds with jolts away from 1 g and drains over ~0.5 s
        float jolt = fabsf(mag - 1.0f) - 0.35f;
        energy = energy * 0.94f + (jolt > 0 ? jolt : 0);
        // Only sustained, vigorous shaking counts: energy has to stay up
        // (gaps under ~0.25 s allowed) for 2.5 s before dizzy and 4 s before
        // falling over. Walking, handling or one jolt never gets there.
        if (energy > SHAKE_LEVEL) { shaking_ms += POLL_MS; calm_ms = 0; }
        else if ((calm_ms += POLL_MS) > 250) shaking_ms = 0;
        (void)shaking_ms;   // shake no longer does anything (dizzy/fall removed, owner 9 Dec)

        // raise: gravity's direction moves 30+ degrees, then holds still
        for (int i = 0; i < 3; i++) slow[i] = slow[i] * 0.8f + g[i] * 0.2f;
        bool steady = fabsf(mag - 1.0f) < 0.08f;
        still_ms = steady ? still_ms + POLL_MS : 0;
        if (!raised && still_ms >= RAISE_STILL_MS && angle_deg(s_rest, slow) > RAISE_ANGLE_DEG) {
            { ESP_LOGI(TAG, "raised"); s_events++; app_post(EV_RAISE, 0); }
            raised = true;
        }
        if (still_ms == 400) orient(slow);   // held still a moment: which side is down
        if (still_ms >= BURST_QUIET_MS) break;
    }
    if (still_ms >= RAISE_STILL_MS) {
        for (int i = 0; i < 3; i++) s_rest[i] = slow[i];
        s_rest_valid = true;
    }
}

static void motion_task(void *arg)
{
    float g[3];
    vTaskDelay(pdMS_TO_TICKS(200));
    if (read_accel(g)) {
        // Woke from deep sleep turned toward you? That counts as a raise.
        if (s_rest_valid && angle_deg(s_rest, g) > RAISE_ANGLE_DEG) { ESP_LOGI(TAG, "raised (tilt)"); s_events++; app_post(EV_RAISE, 0); }
        for (int i = 0; i < 3; i++) s_rest[i] = g[i];
        s_rest_valid = true;
    }
    if (read_accel(g)) orient(g);
    int64_t clock = 0;
    for (;;) {
        // Sleep until the chip pulls INT2. The 1 s timeout is only a safety
        // net for a missed edge: one status read, no accelerometer reads.
        TickType_t before = xTaskGetTickCount();
        xSemaphoreTake(s_irq, pdMS_TO_TICKS(1000));
        clock += (int64_t)(xTaskGetTickCount() - before) * portTICK_PERIOD_MS;
        uint8_t st = rd(REG_STATUS1);
        if (st & 0x02) {
            uint8_t tap = rd(REG_TAP) & 0x03;
            if (tap == 2) { ESP_LOGI(TAG, "double-tap"); s_events++; app_post(EV_TAP, 2); }
        }
        if (st & 0x20) burst(&clock);
    }
}

static esp_err_t configure_engines(uint8_t any_thr)
{
    // Any-Motion: slope over any_thr/32 g on any axis for 3 samples (12 ms at 250 Hz)
    const uint8_t mot1[8] = { any_thr, any_thr, any_thr, 0, 0, 0, 0x07 /* any-motion X|Y|Z, OR */, 0x01 };
    const uint8_t mot2[8] = { 3, 0, 0, 0, 0, 0, 0, 0x02 };
    // Tap: the datasheet's 500 Hz example values, halved for 250 Hz.
    // Priority Z > X > Y: taps on the screen or back land on Z.
    const uint8_t tap1[8] = { 10, 4, 25, 0, 125, 0, 0, 0x01 };   // PeakWindow, Priority, TapWindow, DTapWindow
    const uint8_t tap2[8] = { 8, 32, 0x20, 0x03, 0x90, 0x01, 0, 0x02 };   // Alpha 1/16, Gamma 1/4, PeakMagThr 0.8 g^2, UDMThr 0.4
    ESP_RETURN_ON_ERROR(wr(REG_CTRL7, 0x00), TAG, "sensors off");   // engines are configured with sensors off
    ESP_RETURN_ON_ERROR(wr(REG_CTRL8, 0x80), TAG, "handshake");     // CTRL9 done flag in STATUSINT
    ESP_RETURN_ON_ERROR(ctrl9(CMD_CONFIG_MOTION, mot1), TAG, "motion 1");
    ESP_RETURN_ON_ERROR(ctrl9(CMD_CONFIG_MOTION, mot2), TAG, "motion 2");
    ESP_RETURN_ON_ERROR(ctrl9(CMD_CONFIG_TAP, tap1), TAG, "tap 1");
    ESP_RETURN_ON_ERROR(ctrl9(CMD_CONFIG_TAP, tap2), TAG, "tap 2");
    ESP_RETURN_ON_ERROR(wr(REG_CTRL1, 0x50), TAG, "ctrl1");           // auto-increment, INT2 on
    ESP_RETURN_ON_ERROR(wr(REG_CTRL2, ACC_4G_250HZ), TAG, "ctrl2");
    ESP_RETURN_ON_ERROR(wr(REG_CTRL8, 0x83), TAG, "engines on");      // any-motion + tap, events on INT2
    return wr(REG_CTRL7, 0x21);                                       // accel on, data-ready kept off INT2
}

esp_err_t motion_start(void)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = I2C_ADDR_QMI8658,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(board_i2c(), &cfg, &s_dev), TAG, "add device");
    uint8_t reg = REG_WHO_AM_I, id = 0;
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(s_dev, &reg, 1, &id, 1, 50), TAG, "read id");
    if (id != 0x05) ESP_LOGW(TAG, "unexpected WHO_AM_I 0x%02x (expected 0x05)", id);
    ESP_RETURN_ON_ERROR(configure_engines(ANY_MOTION_AWAKE), TAG, "engines");

    s_irq = xSemaphoreCreateBinary();
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_INT2,
        .mode = GPIO_MODE_INPUT,
        .intr_type = GPIO_INTR_POSEDGE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "int2 pin");
    esp_err_t e = gpio_install_isr_service(0);
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) return e;   // already installed is fine
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(PIN_INT2, on_int2, NULL), TAG, "isr");

    xTaskCreatePinnedToCoreWithCaps(motion_task, "motion", 4096, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM);
    ESP_LOGI(TAG, "motion engines on: any-motion + double-tap on INT2 (GPIO%d)", PIN_INT2);
    return ESP_OK;
}

void motion_kick(void)
{
    if (s_irq) xSemaphoreGive(s_irq);
}

void motion_prepare_sleep(void)
{
    if (!s_dev) return;
    gpio_isr_handler_remove(PIN_INT2);
    if (configure_engines(ANY_MOTION_ASLEEP) != ESP_OK) ESP_LOGW(TAG, "couldn't raise the wake threshold");
    rd(REG_STATUS1);   // clear anything pending so INT2 starts low
}
