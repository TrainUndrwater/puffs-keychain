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
// Since the last take, for battery.log's minute (owner, 20 Dec 1:49 PM: inconsistent vibration): buzzes that aren't quick
// ones, those that went wrong (haptic_buzz_odd), taps skipped as a buzz was on, drops at a full queue, and the
// shortest and longest a tap's buzz really took (0: none)
typedef struct { uint16_t named, cut, slow, fault, skipped, dropped, stuck, tap_min, tap_max; } haptic_tally_t;   // stuck: dropped with the stop failing too
bool haptic_tally_take(haptic_tally_t *out);   // false: nothing to say (at most quick buzzes, all of them right)
void haptic_skipped(void);                     // a tap whose buzz the gate held back: another was playing
int haptic_supply_mv(void);   // the chip's supply at the last good buzz of 20 ms or more, -1: none yet (no I2C here)
uint32_t haptic_quick_count(void);   // taps, detents and ticks played since boot (battery.log's tick; no SD line each)
bool haptic_ensure(void);   // present, or found now on a second look (once, if boot missed it)
int haptic_resonance_hz(void);
bool haptic_resonance_measured(void);   // false: still the datasheet's 170 Hz
// Chip features (owner, 16 Dec 7:01 PM: switchable in the Haptics app, saved, next buzz on)
// 7:09 PM: kick start (acceleration) on for every pattern, smooth sine drive to compare, a tick
// from the speaker with Click
enum { HAPTIC_CHIP_PID = 1, HAPTIC_CHIP_MEMORY = 2, HAPTIC_CHIP_TRACKING = 4, HAPTIC_CHIP_KICK = 8,
       HAPTIC_CHIP_SMOOTH = 16, HAPTIC_CHIP_CLICK = 32,
       HAPTIC_CHIP_CL_BRAKE = 64 };   // phase 2 only: the chip's sensed (closed-loop) brake; off by default
#define HAPTIC_CHIP_ALL 127
// 17 Dec 8:43 AM: chip memory off by default again (its 8/16 strength steps flatten Music up); "hl_chip2"
// drops any older saved choice. The Chip features switch still turns it on.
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
int haptic_stack_left(void);                                  // the haptic task's least stack left (B), -1: none
uint32_t haptic_start_worst_us(void);                         // worst buzz start latency since boot (queued to taken)
bool haptic_busy(void);                                       // a pattern is playing or queued
uint32_t haptic_drive_at(void);      // when the last haptic_play_events first drove the motor, us (0: not yet)

// ---- haptics phase 2 (haptic_event.h): a named haptic, iOS-style ("selection", "light", "success",
// "silent.on", "purr", ...), with its click sound where it has one. Only the Haptics app's Experimental
// section calls this. false: unknown name, or no motor.
bool haptic_play_named(const char *name);   // with the editor's saved edits
#include "haptic_event.h"
bool haptic_play_events(const hx_pattern_t *p);
// The click everywhere (owner, 17 Dec 2:01 PM: "Selection ... the click that I want everywhere"):
// Experimental's Selection, with its saved edits. as: "tap" (a control tap: the clack half as loud, never
// waiting for a cold speaker), "detent", "micro" or HL_CLICK; sound: with Selection's clack
// "tap", every control tap, plays the named Warning instead (owner, 20 Dec 3:29 / 7:01 PM)
bool haptic_click(const char *as, bool sound);                 // any pattern, copied (n <= HX_EV_MAX)
void haptic_hx_edits(int named, hx_edit_t out[HX_EV_MAX]);       // saved edits, 0xFF = default
void haptic_hx_save(int named, const hx_edit_t ed[HX_EV_MAX]);   // NULL: back to the defaults (Reset)
hl_tune_t haptic_lab_tune(int preset);
void haptic_lab_set_tune(int preset, const hl_tune_t *t);    // NULL resets it to the built-in default
void haptic_lab_seq(int preset, hl_seq_t *out);              // the preset as tuned (what a tap on it plays)
