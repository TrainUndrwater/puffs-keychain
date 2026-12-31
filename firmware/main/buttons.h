// BOOT button (GPIO0) and PWR button (via TCA9554 P4).
// With CONFIG_PUFFS_SWAP_BUTTONS (on since 17 Dec) the roles below are swapped: PWR (the top
// button) talks and a BOOT press is EV_BTN_PWR (rest). The events keep their names.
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
void buttons_poke(void);   // look now (the light dot polls slowly)
bool buttons_mark(bool on);                // Force's Teach: the lower button only marks (no rest, no volume, no buzz); false: it can't
unsigned buttons_marks(int64_t *at_us);    // marks since then, and the last one's time (esp_timer), taken in the interrupt
bool buttons_boot_down(void);
bool buttons_pwr_down(void);
