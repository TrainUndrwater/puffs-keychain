// AXP2101 setup using XPowersLib (the library Waveshare's own example uses).
#include "power.h"
#include "board.h"
#include "esp_log.h"
#include "nvs.h"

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
    s_pmu.enableBattDetection();

    // Charging profile for the EEMB LP402535 (3.7 V, 320 mAh), gentle for a
    // long life (owner, 9 Dec): 200 mA (~0.6C, under 1C) to fill, 25 mA to
    // start a flat cell and to call it full, and to 4.1 V (~85-90%) unless
    // Settings > Device > "Charge to 100%" is on (4.2 V). The keychain
    // mostly sits plugged in, and a lower top voltage is what saves a cell.
    s_pmu.setPrechargeCurr(XPOWERS_AXP2101_PRECHARGE_25MA);
    s_pmu.setChargerConstantCurr(XPOWERS_AXP2101_CHG_CUR_200MA);
    s_pmu.setChargerTerminationCurr(XPOWERS_AXP2101_CHG_ITERM_25MA);
    s_pmu.setChargeTargetVoltage(power_full_charge() ? XPOWERS_AXP2101_CHG_VOL_4V2 : XPOWERS_AXP2101_CHG_VOL_4V1);
    s_pmu.enableCellbatteryCharge();
    s_pmu.enableDieOverTempDetect();   // the chip slows charging itself when hot
    // the PMU's own last-resort cut-off; the firmware turns off cleanly first, at 3.3 V
    s_pmu.setSysPowerDownVoltage(3000);
    power_log_regs();

    power_status_t st = power_read();
    ESP_LOGI(TAG, "battery=%d usb=%d charging=%d %d%% %dmV",
             st.battery, st.usb, st.charging, st.percent, st.battery_mv);
    return ESP_OK;
}

static bool s_full = false, s_full_read = false;
extern "C" bool power_full_charge(void)
{
    if (!s_full_read) {
        s_full_read = true;
        nvs_handle_t n;
        uint8_t v = 0;
        if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "chg100", &v); nvs_close(n); }
        s_full = v;
    }
    return s_full;
}

extern "C" void power_set_full_charge(bool on)
{
    s_full = on; s_full_read = true;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) { nvs_set_u8(n, "chg100", on); nvs_commit(n); nvs_close(n); }
    if (s_ok) s_pmu.setChargeTargetVoltage(on ? XPOWERS_AXP2101_CHG_VOL_4V2 : XPOWERS_AXP2101_CHG_VOL_4V1);
    ESP_LOGI(TAG, "charge to %s", on ? "4.2 V (100%)" : "4.1 V (~90%)");
    power_log_regs();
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

extern "C" power_status_t power_read(void)
{
    power_status_t st = {};
    st.percent = -1;
    if (!s_ok) return st;
    st.ok = true;
    st.battery = s_pmu.isBatteryConnect();
    st.usb = s_pmu.isVbusIn();
    st.charging = s_pmu.isCharging();
    if (st.battery) {
        st.percent = s_pmu.getBatteryPercent();
        st.battery_mv = s_pmu.getBattVoltage();
    }
    if (st.usb) st.usb_mv = s_pmu.getVbusVoltage();
    return st;
}
