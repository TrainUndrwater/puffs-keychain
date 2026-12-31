// Motion from the QMI8658: raise to wake, shakes and taps.
//
// The chip's own engines do the watching: Any-Motion and Tap run inside the
// QMI8658 and pull its INT2 line (GPIO21) when something happens. The S3
// sleeps on that line, and only reads the accelerometer in a short burst
// after motion to tell a raise from a shake. INT2 can also wake the S3 from
// deep sleep later.
//
// Posts EV_RAISE (picked up and turned toward you), (shake detection removed) ... for
// a shake (dizzy) or 2 for a big shake (falls over), and EV_TAP with arg 2
// for a double-tap on the case. Thresholds are first guesses; tune them on
// the board.
#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

esp_err_t motion_start(void);
// Before deep sleep: only a real pick-up (or a double-tap) should wake it.
void motion_prepare_sleep(void);
// After a green-dot nap woken by INT2: its edge came while the chip slept, so look now.
void motion_kick(void);

// for the haptic device test
int motion_event_count(void);   // raises and double-taps posted since boot
int motion_vibe_mg(int ms);     // case shake over ms: spread of |a| in mg (-1 without the IMU)
bool motion_accel_mg(int16_t mg[3]);   // x, y, z now, mg (Force; any task). false: no IMU
bool motion_six_on(bool on);            // Force's Teach: the turn-rate sensor too, only while it runs
bool motion_six(int16_t v[6]);         // x, y, z now (1/8192 g), then the turning (1/256 degree a second). Any task
int motion_trace(int16_t *mg, int n);   // |a| in mg every 2 ms, n samples (0 without the IMU)

// Being carried now (a steady run of steps, motion_carry_logic.h; not a tap or a turn in the hand). ended_ms: when the
// last carried spell ended (0: none yet), ms since boot. Any task.
bool motion_carried(int64_t *ended_ms);
