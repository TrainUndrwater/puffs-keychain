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

// The green dot (20 Dec): light sleep for up to max_ms with everything kept.
// Wakes at once on a pick-up, a touch or the rest button. Call with Wi-Fi off and the display
// lock held. NAP_NONE: didn't sleep (something already asking, or too short).
#include <stdint.h>
typedef enum { NAP_NONE, NAP_TIMER, NAP_PIN, NAP_TOUCH, NAP_MOTION } nap_wake_t;
nap_wake_t pwrsleep_nap(int max_ms);

// The dot by day (21 Dec): Wi-Fi stays joined and the chip light-sleeps by itself between beacons.
// on: LVGL and its tick pause, the pins wake it, 80 MHz while up. off: everything as before. Main loop only,
// without the display lock. False: couldn't (a pin already asking, or LVGL busy).
bool pwrsleep_light(bool on);
bool pwrsleep_light_on(void);
void pwrsleep_light_wait(int ms);   // until ms pass, a pin wakes it, or a poke
bool pwrsleep_light_pin(void);      // a touch or the rest button since it went on; a jolt only starts the motion task's look (EV_RAISE)
bool pwrsleep_light_touch(void);    // ... and it was a touch (told once): wakes the screen by itself, the finger may be gone already
void pwrsleep_light_poke(void);     // any task: the main loop has something to do
uint32_t pwrsleep_light_sleeps(void);
void pwrsleep_exit_ram(unsigned *free_kb, unsigned *blk_kb);   // internal RAM as the light dot last ended, KB
uint32_t pwrsleep_nap_ms(void);   // ms asleep in naps since boot (battery.log's "nap" share)
