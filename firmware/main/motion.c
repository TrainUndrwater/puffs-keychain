#include "motion.h"
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_check.h"
#include "esp_log.h"
#include "app.h"
#include "board.h"

static const char *TAG = "motion";
static i2c_master_dev_handle_t s_dev;

// QMI8658 registers (datasheet rev. 0.9)
#define REG_WHO_AM_I  0x00   // reads 0x05
#define REG_CTRL1     0x02   // bit 6: register auto-increment
#define REG_CTRL2     0x03   // accel full scale [6:4], data rate [3:0]
#define REG_CTRL7     0x08   // bit 0: accel on
#define REG_AX_L      0x35   // AX, AY, AZ: little-endian int16
#define ACC_4G_125HZ  0x16   // +/-4 g, 125 Hz
#define LSB_PER_G     8192.0f

#define POLL_MS          20      // 50 Hz is plenty
#define SHAKE_LEVEL      1.0f    // energy for "dizzy"
#define BIG_SHAKE_LEVEL  3.2f    // energy for "falls over"
#define SHAKE_COOLDOWN   3000    // ms between reactions
#define RAISE_ANGLE_DEG  30.0f
#define RAISE_STILL_MS   250

static esp_err_t wr(uint8_t reg, uint8_t val)
{
    uint8_t b[2] = { reg, val };
    return i2c_master_transmit(s_dev, b, 2, 50);
}

static bool read_accel(float g[3])
{
    uint8_t reg = REG_AX_L, raw[6];
    if (i2c_master_transmit_receive(s_dev, &reg, 1, raw, 6, 50) != ESP_OK) return false;
    for (int i = 0; i < 3; i++) g[i] = (int16_t)(raw[2 * i] | raw[2 * i + 1] << 8) / LSB_PER_G;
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

static void motion_task(void *arg)
{
    float g[3], rest[3] = { 0, 0, 1 }, slow[3] = { 0, 0, 1 };
    float energy = 0;
    int64_t still_ms = 0, last_shake = -SHAKE_COOLDOWN;
    bool have_rest = false;
    TickType_t t = xTaskGetTickCount();
    for (int64_t now = 0;; now += POLL_MS) {
        vTaskDelayUntil(&t, pdMS_TO_TICKS(POLL_MS));
        if (!read_accel(g)) continue;
        float mag = sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);

        // shake: energy builds with jolts away from 1 g and drains over ~0.5 s
        float jolt = fabsf(mag - 1.0f) - 0.35f;
        energy = energy * 0.94f + (jolt > 0 ? jolt : 0);
        if (now - last_shake > SHAKE_COOLDOWN && energy > SHAKE_LEVEL) {
            // keep listening a moment so a big shake isn't cut short as "dizzy"
            if (energy > BIG_SHAKE_LEVEL) {
                app_post(EV_SHAKE, 2);
                last_shake = now;
                energy = 0;
            } else if (jolt <= 0) {   // the shake has eased off
                app_post(EV_SHAKE, 1);
                last_shake = now;
                energy = 0;
            }
        }

        // raise to wake: the resting direction of gravity changes by 30+ degrees
        // and then holds still, like lifting it up to look at it
        for (int i = 0; i < 3; i++) slow[i] = slow[i] * 0.8f + g[i] * 0.2f;
        bool steady = fabsf(mag - 1.0f) < 0.08f;
        still_ms = steady ? still_ms + POLL_MS : 0;
        if (still_ms >= RAISE_STILL_MS) {
            if (!have_rest) {
                for (int i = 0; i < 3; i++) rest[i] = slow[i];
                have_rest = true;
            } else if (angle_deg(rest, slow) > RAISE_ANGLE_DEG) {
                app_post(EV_RAISE, 0);
                for (int i = 0; i < 3; i++) rest[i] = slow[i];
            } else {
                for (int i = 0; i < 3; i++) rest[i] = rest[i] * 0.99f + slow[i] * 0.01f;   // slow drift
            }
        }
    }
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
    ESP_RETURN_ON_ERROR(wr(REG_CTRL1, 0x40), TAG, "ctrl1");
    ESP_RETURN_ON_ERROR(wr(REG_CTRL2, ACC_4G_125HZ), TAG, "ctrl2");
    ESP_RETURN_ON_ERROR(wr(REG_CTRL7, 0x01), TAG, "ctrl7");
    xTaskCreatePinnedToCore(motion_task, "motion", 3072, NULL, 3, NULL, 0);
    ESP_LOGI(TAG, "accelerometer on: raise to wake, shake to get dizzy");
    return ESP_OK;
}
