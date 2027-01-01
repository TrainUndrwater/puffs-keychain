// wallclock.c: PCF85063 real-time clock. Keeps UTC time across reboots so file names
// (the header, wallclock.h, describes how it is used)
#include "sdkconfig.h"
#include "wallclock.h"
#include <string.h>
#include <sys/time.h>
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"

static const char *TAG = "rtc";
static i2c_master_dev_handle_t s_dev;

// PCF85063 registers (datasheet section 8.2)
#define REG_CONTROL_1   0x00
#define REG_SECONDS     0x04   // bit 7 = OS (oscillator stopped, time invalid)

static uint8_t bcd2bin(uint8_t v) { return (v >> 4) * 10 + (v & 0x0f); }
static uint8_t bin2bcd(uint8_t v) { return ((v / 10) << 4) | (v % 10); }

bool wallclock_valid(void)
{
    return time(NULL) > 1735689600;  // 2025-01-01
}

esp_err_t wallclock_init(void)
{
    if (!board_i2c_probe(I2C_ADDR_PCF85063)) {
        ESP_LOGW(TAG, "PCF85063 not found");
        return ESP_ERR_NOT_FOUND;
    }
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = I2C_ADDR_PCF85063,
        .scl_speed_hz = 400000,
    };
    if (!s_dev) ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(board_i2c(), &cfg, &s_dev), TAG, "add device");

    uint8_t reg = REG_SECONDS, r[7];
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(s_dev, &reg, 1, r, sizeof(r), 100), TAG, "read");
    if (r[0] & 0x80) {
        ESP_LOGW(TAG, "RTC lost power; time unknown until the Mac syncs it");
        setenv("TZ", CONFIG_PUFFS_TZ, 1);   // it comes later, and is local then too
        tzset();
        return ESP_OK;
    }
    struct tm t = {
        .tm_sec  = bcd2bin(r[0] & 0x7f),
        .tm_min  = bcd2bin(r[1] & 0x7f),
        .tm_hour = bcd2bin(r[2] & 0x3f),
        .tm_mday = bcd2bin(r[3] & 0x3f),
        .tm_mon  = bcd2bin(r[5] & 0x1f) - 1,
        .tm_year = bcd2bin(r[6]) + 100,   // 2000-2099
    };
    setenv("TZ", "UTC0", 1);
    tzset();
    time_t epoch = mktime(&t);
    struct timeval tv = { .tv_sec = epoch };
    settimeofday(&tv, NULL);
    setenv("TZ", CONFIG_PUFFS_TZ, 1);   // the clock on screen is local; file names use gmtime
    tzset();
    ESP_LOGI(TAG, "time from RTC: %04d-%02d-%02d %02d:%02d:%02d UTC",
             t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    return ESP_OK;
}

esp_err_t wallclock_set(time_t utc)
{
    struct timeval tv = { .tv_sec = utc };
    settimeofday(&tv, NULL);
    if (!s_dev) return ESP_ERR_INVALID_STATE;
    struct tm t;
    gmtime_r(&utc, &t);
    uint8_t buf[8] = {
        REG_SECONDS,
        bin2bcd(t.tm_sec),        // also clears OS flag
        bin2bcd(t.tm_min),
        bin2bcd(t.tm_hour),
        bin2bcd(t.tm_mday),
        (uint8_t)t.tm_wday,
        bin2bcd(t.tm_mon + 1),
        bin2bcd(t.tm_year - 100),
    };
    return i2c_master_transmit(s_dev, buf, sizeof(buf), 100);
}
