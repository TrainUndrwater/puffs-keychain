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
int haptic_resonance_hz(void);
bool haptic_resonance_measured(void);   // false: still the datasheet's 170 Hz
// Chip features (owner, 16 Dec 7:01 PM: switchable in the Haptics app, saved, next buzz on)
// 7:09 PM: kick start (acceleration) on for every pattern, smooth sine drive to compare, a tick
// from the speaker with Click
enum { HAPTIC_CHIP_PID = 1, HAPTIC_CHIP_MEMORY = 2, HAPTIC_CHIP_TRACKING = 4, HAPTIC_CHIP_KICK = 8,
       HAPTIC_CHIP_SMOOTH = 16, HAPTIC_CHIP_CLICK = 32 };
#define HAPTIC_CHIP_ALL 63
// 8:37 PM: Up no longer built and Error felt wrong. Chip memory (8 or 16 strength steps, 5.44 ms timing)
// is off by default, and the kick only helps click-length pulses (haptic.c)
#define HAPTIC_CHIP_DEFAULT (HAPTIC_CHIP_TRACKING | HAPTIC_CHIP_KICK | HAPTIC_CHIP_CLICK)
int haptic_chip(void);
void haptic_set_chip(int flags);
void haptic_remeasure(void);   // a short buzz at resonance; its measured period is saved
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
    int res_per, res_meas;   // LRA_PER in use (measured resonance, else 170 Hz), last measured (0 = none yet)
    int wm_stored, wm_plays; // presets in the chip's waveform memory, plays from it since boot (-1: memory off)
    int chip, limited, no_kick;   // Chip features flags; plays clamped at ABSMAX (E_WARNING); patterns kicked no more
    int vdd_mv, imp_mohm;    // supply the chip last measured during a buzz; motor impedance it measured
} haptic_info_t;
void haptic_info(haptic_info_t *out);
// blocks until the queue is empty and the last pattern has finished (or timeout_ms passes)
bool haptic_wait_idle(int timeout_ms);

// ---- the Haptics lab (haptic_lab.c): its own step lists, and a saved tune per preset
#include "haptic_lab_logic.h"
void haptic_play_seq(const hl_seq_t *q, const char *name);   // checked (hl_check) first; unsafe ones never play
bool haptic_busy(void);                                       // a pattern is playing or queued
hl_tune_t haptic_lab_tune(int preset);
void haptic_lab_set_tune(int preset, const hl_tune_t *t);    // NULL resets it to the built-in default
void haptic_lab_seq(int preset, hl_seq_t *out);              // the preset as tuned (what a tap on it plays)
