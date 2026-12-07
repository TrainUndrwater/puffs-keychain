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

#ifdef __cplusplus
}
#endif
