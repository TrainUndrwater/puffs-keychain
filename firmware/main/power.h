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
    int  percent;        // -1 if unknown; 100 at the 4.1 V cap, in steps of 5
    int  gauge;          // the chip's own fuel-gauge percent (-1 if unknown)
    int  battery_mv;
    int  usb_mv;
} power_status_t;

// Settings > Battery: read by a background task once a second while Settings keeps asking
#define POWER_NO_TEMP (-10000)
typedef struct {
    bool fresh;          // a reading has been made
    power_status_t st;
    int phase;           // charger: 0 trickle, 1 pre, 2 constant current, 3 constant voltage, 4 done, 5 stopped
    int die_c10;         // the charger chip's temperature, tenths of a degree (POWER_NO_TEMP if none)
    int charge_ma;       // the charge current limit we set (not measured: the chip has no current meter)
    int stop_mv;         // charging stops here
} power_detail_t;
void power_detail_watch(void);           // ask for readings (they stop 3 s after the last ask)
power_detail_t power_detail(void);       // the latest, without touching I2C

esp_err_t power_init(void);
power_status_t power_read(void);
int power_batt_mv(void);                 // the battery's voltage alone, now (0: none)
void power_why(int *on, int *off);       // the chip's record of its last switch on and off (power_why_logic.h); read, never written
void power_log_regs(void);
void power_off(void);                    // the PMU turns everything off

#ifdef __cplusplus
}
#endif
