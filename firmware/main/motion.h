// Motion from the QMI8658 accelerometer: raise to wake, and shakes.
//
// Posts EV_RAISE when the keychain is picked up and turned toward you (a
// tilt of 30+ degrees that then holds still), and EV_SHAKE with arg 1 for a
// shake (the critter gets dizzy) or 2 for a big, long shake (it falls over
// and gets back up). Thresholds are first guesses; tune them on the board.
#pragma once
#include "esp_err.h"

esp_err_t motion_start(void);
