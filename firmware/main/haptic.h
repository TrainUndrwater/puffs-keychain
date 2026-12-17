// Haptics: the SparkFun DA7280 LRA buzzer on the 8-pin header (wiring: docs/HAPTIC.md).
//
// haptic_start() looks for the driver once at boot on the header GPIOs (any SDA/SCL order),
// sets it up for the motor and starts a small task. haptic_play() queues a pattern and returns
// at once; with no motor fitted every call does nothing, so the rest of the firmware never has
// to check.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "haptic_logic.h"

esp_err_t haptic_start(void);
bool haptic_present(void);
void haptic_play(haptic_id_t id);
void haptic_stop(void);

// strength 0..100 % (saved; 0 = off). Default 100.
void haptic_set_strength(int pct);
int haptic_strength(void);

// for the tests: where it was found and what the chip says
typedef struct {
    bool present;
    int sda, scl;
    uint8_t chip_rev, irq_event1, top_cfg1, actuator1, actuator2, actuator3, v2i_h, v2i_l, per_h, per_l;
    int played, faults;   // patterns played since boot, patterns that ended with a fault bit
} haptic_info_t;
void haptic_info(haptic_info_t *out);
// blocks until the queue is empty and the last pattern has finished (or timeout_ms passes)
bool haptic_wait_idle(int timeout_ms);
