// AXP2101 power management: charging setup and battery readings.
#pragma once
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool ok;             // PMU answered
    bool battery;        // battery connected
    bool usb;            // USB power present
    bool charging;
    int  percent;        // -1 if unknown
    int  battery_mv;
    int  usb_mv;
} power_status_t;

esp_err_t power_init(void);
power_status_t power_read(void);
bool power_full_charge(void);            // Settings: charge to 4.2 V (else 4.1 V, kinder to the cell)
void power_set_full_charge(bool on);
void power_log_regs(void);
void power_off(void);                    // the PMU turns everything off

#ifdef __cplusplus
}
#endif
