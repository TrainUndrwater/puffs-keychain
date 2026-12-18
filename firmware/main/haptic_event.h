// haptic_event.h: haptics phase 2 (owner, 17 Dec 1:06 PM: "be ambitious", Apple-style). A pattern is
// a short list of events, like Core Haptics / AHAP: a transient (a tap) or a continuous buzz, each with
// an intensity and a sharpness (0-100 here for 0.0-1.0), a start time, and for a buzz a length, an
// attack and decay, and optional intensity / sharpness curves. hx_render turns one into segments the
// player in haptic.c streams to the DA7280. Pure C, no ESP-IDF: host-tested (tests/host/test_haptic_event.py).
//
// Only the Haptics app's Experimental section reaches this; nothing that exists today plays through it.
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define HX_TRANSIENT  0
#define HX_CONTINUOUS 1

typedef struct { uint16_t t_ms; uint8_t v; } hx_point_t;   // a curve point: v 0-100 at t_ms into the event

typedef struct {
    uint8_t kind;                   // HX_TRANSIENT or HX_CONTINUOUS
    uint8_t i, s;                   // intensity, sharpness: 0-100
    uint16_t at_ms;                 // start, from the pattern's start
    uint16_t dur_ms;                // continuous only
    uint8_t attack_ms, decay_ms;    // continuous only: linear ramps in and out
    const hx_point_t *icurve;       // optional, continuous only: intensity x curve (0-100), times inside dur
    uint8_t icurve_n;
    const hx_point_t *scurve;       // optional, continuous only: sharpness over time (replaces s)
    uint8_t scurve_n;
} hx_event_t;

#define HX_SOUND_NONE  0
#define HX_SOUND_CLACK 1            // the click sound at full Click volume
#define HX_SOUND_SOFT  2            // the click sound half as loud

typedef struct {
    const char *name;
    uint8_t sound;                  // HX_SOUND_*: started together with the first event
    uint8_t n;
    const hx_event_t *ev;
} hx_pattern_t;

// ---- what the player streams: one drive level for a time, at a drive frequency
#define HX_SEG_KICK   1             // the chip's kick start (acceleration) for this drive: near resonance only
#define HX_SEG_BRAKE  2             // a brake: half a cycle of reverse drive at resonance (or the chip's, closed loop)
typedef struct {
    int16_t level;                  // 0-127 drive, 0 a pause, < 0 a brake's reverse level
    uint16_t us;                    // how long
    uint16_t hz;                    // drive frequency (from sharpness); brakes and pauses: resonance
    uint8_t flags;                  // HX_SEG_*
} hx_seg_t;
#define HX_SEG_MAX   96
#define HX_MAX_MS    1500           // a named haptic is short
#define HX_CHUNK_MS  10             // a continuous event is sampled every 10 ms (its curves and ramps)

// Sharpness -> drive frequency around the motor's resonance. The usable band: about +/- 8.5 % (145-172 Hz
// at 158). Further out the coin LRA's amplitude falls below half and the drive is out of step with
// the motor, which is what rang on at ~177 and 184 Hz on 17 Dec.
#define HX_SHARP_LO_PCT  915        // sharpness 0:   91.5 % of resonance (x10)
#define HX_SHARP_HI_PCT  1085       // sharpness 100: 108.5 %
#define HX_KICK_WINDOW   10         // |sharpness - 50| at most this: close enough to resonance for tracking + kick
#define HX_BRAKE_MIN_S   30         // sharpness under this: no brake, it rings a little (a soft tap)

int hx_level(int intensity);                 // 0-100 -> 0-127 drive (never rounds a non-zero intensity to 0)
int hx_hz(int sharpness, int res_hz);        // 0-100 -> drive frequency
int hx_brake_level(int sharpness);           // a brake's reverse level: harder for sharper (-60 to -127)
int hx_cycle_us(int hz);                     // one cycle at hz, in us

// Checks a pattern: events in time order, none overlapping, values in range, short enough.
// NULL when good, else why not.
const char *hx_check(const hx_pattern_t *p);

// Segments for a pattern, at the motor's resonance res_hz. Returns how many, or -1 if it doesn't fit / is bad.
// A transient: one drive cycle at its frequency, scaled by intensity (kick start if near resonance), then
// the brake unless it's soft. A continuous event: 10 ms chunks with ramps and curves applied, then the brake.
int hx_render(const hx_pattern_t *p, int res_hz, hx_seg_t *out, int max);
int hx_render_us(const hx_seg_t *s, int n);  // how long the segments play

// The named set (iOS's UIFeedbackGenerator names plus ours): selection, light, medium, heavy, soft,
// rigid, success, warning, error, silent.on, silent.off, purr, music.up, music.down
#define HX_EV_MAX 8                  // events in one named haptic at most
int hx_named_count(void);
const hx_pattern_t *hx_named(int i);
const hx_pattern_t *hx_named_find(const char *name);   // NULL if unknown
int hx_named_index(const char *name);                   // -1 if unknown

// Saved edits (the Experimental editor): an intensity and sharpness per event, 0xFF = the default.
// hx_apply copies a pattern's events into out[HX_EV_MAX] with the edits applied.
typedef struct { uint8_t i, s; } hx_edit_t;
int hx_apply(const hx_pattern_t *p, const hx_edit_t *ed, hx_event_t *out);

// The Feel pad (Experimental): a tap plays when the finger has gone HX_PAD_STEP_PX since the last one
// and HX_PAD_GAP_MS have passed: at most ~16 a second however fast it moves.
#define HX_PAD_STEP_PX 25
#define HX_PAD_GAP_MS  60
bool hx_pad_should_play(int travel_px, int since_ms);
