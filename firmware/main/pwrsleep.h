// Battery saving: deep sleep when it's on battery and nobody is using it.
//
// Plugged in (shelf mode) it never sleeps and listens for the wake word.
// On battery, after the critter has dozed for a while, everything shuts
// down except the chip's tiny RTC core. It wakes on:
//   BOOT (GPIO0), a screen tap (touch INT, GPIO11), motion (IMU INT2, GPIO21)
// and, every few minutes, a timer that only checks whether USB power has
// arrived (then it stays awake for shelf mode), otherwise it sleeps again
// within a fraction of a second. Waking is a fresh boot.
#pragma once
#include <stdbool.h>

typedef enum { WAKE_POWER_ON, WAKE_BUTTON_OR_TAP, WAKE_MOTION, WAKE_TIMER } wake_reason_t;

// Call early in app_main, right after power_init(): works out why we woke,
// and goes straight back to sleep after a timer wake with no USB power.
wake_reason_t pwrsleep_boot(void);
// Shuts down audio, screen and Wi-Fi, then deep-sleeps. Doesn't return.
void pwrsleep_now(void);
