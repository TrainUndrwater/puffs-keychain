// BOOT button (GPIO0) and PWR button (via TCA9554 P4).
//   BOOT short press  -> EV_BTN_NOTE
//   (EV_BTN_NOTE_LONG is no longer posted)
//   (milestone 5: BOOT hold = push-to-talk, EV_PTT_START / EV_PTT_END)
//   PWR short press   -> EV_BTN_PWR
// Holding PWR for several seconds is handled by the AXP2101 itself
// (hardware power off), so the firmware only uses short presses.
#pragma once
#include <stdbool.h>
#include "esp_err.h"

esp_err_t buttons_start(void);
bool buttons_boot_down(void);
bool buttons_pwr_down(void);
