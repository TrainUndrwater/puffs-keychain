// AXP2101 setup using XPowersLib (the library Waveshare's own example uses).
#include "power.h"
#include "board.h"
#include "esp_log.h"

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

    // Charging profile for the EEMB LP402535 (3.7 V, 320 mAh).
    // Waveshare's example uses 400 mA, which is above 1C for this cell.
    // 200 mA (~0.6C) is gentler and fills it in about 2 hours.
    s_pmu.setPrechargeCurr(XPOWERS_AXP2101_PRECHARGE_50MA);
    s_pmu.setChargerConstantCurr(XPOWERS_AXP2101_CHG_CUR_200MA);
    s_pmu.setChargerTerminationCurr(XPOWERS_AXP2101_CHG_ITERM_25MA);
    s_pmu.setChargeTargetVoltage(XPOWERS_AXP2101_CHG_VOL_4V2);

    power_status_t st = power_read();
    ESP_LOGI(TAG, "battery=%d usb=%d charging=%d %d%% %dmV",
             st.battery, st.usb, st.charging, st.percent, st.battery_mv);
    return ESP_OK;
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
