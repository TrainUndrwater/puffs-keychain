// AXP2101 setup using XPowersLib (the library Waveshare's own example uses).
#include "power.h"
#include "board.h"
#include "esp_log.h"
#include "nvs.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define XPOWERS_CHIP_AXP2101
#include "XPowersLib.h"

static const char *TAG = "power";
static XPowersPMU s_pmu;
static bool s_ok = false;

extern "C" esp_err_t power_init(void)
{
    if (!s_pmu.begin(board_i2c(), I2C_ADDR_AXP2101)) {
        ESP_LOGE(TAG, "AXP2101 not found");
        return ESP_ERR_NOT_FOUND;
    }
    s_ok = true;

    // This board has no battery thermistor. Waveshare's example notes that
    // leaving TS detection on causes abnormal charging.
    s_pmu.disableTSPinMeasure();

    s_pmu.enableVbusVoltageMeasure();
    s_pmu.enableBattVoltageMeasure();
    s_pmu.enableSystemVoltageMeasure();
    s_pmu.enableTemperatureMeasure();   // the chip's own die temperature (Settings > Battery, 17 Dec)
    s_pmu.enableBattDetection();

    // Charging profile, fixed and gentle for a long life (owner, 9 Dec: no "charge
    // to 100%" option). The cell since 16 Dec 10:45 PM: YTKavq 102535, 800 mAh
    // (label 850), 425 mA max charge: 400 mA (0.5C) to fill (was 200 mA for the old
    // 320 mAh EEMB LP402535), 25 mA to start a flat cell and to call it full, and to
    // 4.1 V (~85-90% of the cell's capacity). The AXP2101's gauge has no capacity
    // setting: it learns the new cell over a few cycles (the voltage estimate covers it). The keychain mostly sits plugged
    // in, and a lower top voltage is what saves a cell.
    // Precharge is written directly: XPowersLib masks only two of the four
    // current bits of 0x61, which left the chip's default 125 mA in place.
    s_pmu.writeRegister(0x61, (s_pmu.readRegister(0x61) & 0xF0) | 0x01);   // 25 mA steps: 1 = 25 mA
    s_pmu.setChargerConstantCurr(XPOWERS_AXP2101_CHG_CUR_400MA);   // 0x62 = 0x0A
    s_pmu.setChargerTerminationCurr(XPOWERS_AXP2101_CHG_ITERM_25MA);
    s_pmu.setChargeTargetVoltage(XPOWERS_AXP2101_CHG_VOL_4V1);
    s_pmu.enableCellbatteryCharge();
    s_pmu.enableDieOverTempDetect();   // the chip slows charging itself when hot
    // the PMU's own last-resort cut-off; the firmware turns off cleanly first, at 3.3 V
    s_pmu.setSysPowerDownVoltage(3000);
    power_log_regs();
    {   // the old "Charge to 100%" setting is gone (owner, 9 Dec): drop its key
        nvs_handle_t n;
        if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) {
            if (nvs_erase_key(n, "chg100") == ESP_OK) nvs_commit(n);
            nvs_close(n);
        }
    }

    power_status_t st = power_read();
    ESP_LOGI(TAG, "battery=%d usb=%d charging=%d %d%% (gauge %d%%) %dmV",
             st.battery, st.usb, st.charging, st.percent, st.gauge, st.battery_mv);
    return ESP_OK;
}

extern "C" int power_batt_mv(void) { return s_ok ? s_pmu.getBattVoltage() : 0; }
extern "C" void power_why(int *on, int *off)
{
    *on = s_ok ? s_pmu.readRegister(XPOWERS_AXP2101_PWRON_STATUS) : -1;
    *off = s_ok ? s_pmu.readRegister(XPOWERS_AXP2101_PWROFF_STATUS) : -1;
}

// the charger's registers, read back, so what's set can be checked in the log
extern "C" void power_log_regs(void)
{
    if (!s_ok) return;
    static const uint8_t regs[] = { 0x00, 0x01, 0x18, 0x24, 0x50, 0x61, 0x62, 0x63, 0x64, 0x67 };
    char line[160];
    int k = 0;
    for (size_t i = 0; i < sizeof(regs); i++)
        k += snprintf(line + k, sizeof(line) - k, " %02X=%02X", regs[i], s_pmu.readRegister(regs[i]) & 0xFF);
    ESP_LOGI(TAG, "regs:%s", line);
}

// a clean power-off (the caller has saved what it needs)
extern "C" void power_off(void)
{
    if (s_ok) s_pmu.shutdown();
}

// The gauge reads 0% until it has learned a new battery: until then, an
// estimate from the voltage (a typical lithium cell at rest, 4.2 V = 100%).
static int from_voltage(int mv)
{
    static const int16_t t[][2] = {{3300, 0}, {3500, 5}, {3600, 12}, {3700, 30}, {3750, 42}, {3800, 52},
                                   {3850, 62}, {3900, 70}, {3950, 77}, {4000, 83}, {4050, 88}, {4100, 92},
                                   {4200, 100}};
    if (mv <= t[0][0]) return 0;
    for (int i = 1; i < 13; i++)
        if (mv <= t[i][0])
            return t[i - 1][1] + (mv - t[i - 1][0]) * (t[i][1] - t[i - 1][1]) / (t[i][0] - t[i - 1][0]);
    return 100;
}

extern "C" power_status_t power_read(void)
{
    power_status_t st = {};
    st.percent = -1;
    if (!s_ok) return st;
    st.ok = true;
    st.battery = s_pmu.isBatteryConnect();
    st.usb = s_pmu.isVbusIn();
    st.charging = s_pmu.isCharging();
    st.gauge = -1;
    if (st.battery) {
        st.gauge = s_pmu.getBatteryPercent();
        st.battery_mv = s_pmu.getBattVoltage();
        // The gauge counts 4.2 V as full; charging stops at 4.1 V, which it
        // calls about 90%. Shown so the cap reads 100%, in steps of 5, and 100
        // once the charger says it's done (status 0x01 bits 2:0 = 4).
        // a new cell: the gauge starts at 0, then creeps up from a wrong guess
        // (5% at 4.08 V, 9 Dec) until it has learned it; while it's far from the
        // voltage's estimate, the estimate is shown
        int g = st.gauge;
        if (st.battery_mv > 3000) {
            int v = from_voltage(st.battery_mv - (st.charging ? 100 : 0));
            if (g < 0 || g - v > 25 || v - g > 25) g = v;
        }
        if (g >= 0) {
            int p = (g * 100 + 45) / 90;
            p = (p + 2) / 5 * 5;
            if (st.usb && (s_pmu.readRegister(0x01) & 0x07) == 4) p = 100;
            st.percent = p > 100 ? 100 : p;
        }
    }
    if (st.usb) st.usb_mv = s_pmu.getVbusVoltage();
    return st;
}

// Settings > Battery (owner, 17 Dec 11:12 AM): the readings, made by a small task once a second while
// Settings asks for them (power_detail_watch), never on the screen's task; nothing is read otherwise
static power_detail_t s_det;
static portMUX_TYPE s_det_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int64_t s_det_want_until;   // us
static TaskHandle_t s_det_task;
static void det_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (esp_timer_get_time() > s_det_want_until) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); continue; }
        power_detail_t d = {};
        d.st = power_read();
        if (d.st.ok) {
            d.phase = s_pmu.readRegister(0x01) & 0x07;   // 0 trickle, 1 pre, 2 constant current, 3 constant voltage, 4 done, 5 stopped
            float c = s_pmu.getTemperature();
            d.die_c10 = c > -40 && c < 150 ? (int)(c * 10) : POWER_NO_TEMP;
        } else d.die_c10 = POWER_NO_TEMP;
        d.charge_ma = 400;      // the limit set in power_init: the chip has no current meter
        d.stop_mv = 4100;
        d.fresh = true;
        portENTER_CRITICAL(&s_det_mux);
        s_det = d;
        portEXIT_CRITICAL(&s_det_mux);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
extern "C" void power_detail_watch(void)
{
    s_det_want_until = esp_timer_get_time() + 3000000;   // the task stops 3 s after the last ask
    if (!s_det_task) {
        if (xTaskCreatePinnedToCoreWithCaps(det_task, "pwrdet", 3072, NULL, 2, &s_det_task, 1, MALLOC_CAP_SPIRAM) != pdPASS) s_det_task = NULL;
    } else xTaskNotifyGive(s_det_task);
}
extern "C" power_detail_t power_detail(void)
{
    portENTER_CRITICAL(&s_det_mux);
    power_detail_t d = s_det;
    portEXIT_CRITICAL(&s_det_mux);
    return d;
}
