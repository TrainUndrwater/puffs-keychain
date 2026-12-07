// PCF85063 real-time clock. Keeps UTC time across reboots so file names
// carry real timestamps. The Mac companion sets it on every sync.
#pragma once
#include <stdbool.h>
#include <time.h>
#include "esp_err.h"

esp_err_t wallclock_init(void);           // reads the RTC and sets system time
esp_err_t wallclock_set(time_t utc);  // sets both system time and RTC
bool wallclock_valid(void);          // true once time is after 2025
