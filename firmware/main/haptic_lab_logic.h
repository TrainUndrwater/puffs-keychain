// The Haptics lab (experimental app, the person 16 Dec 5:58 PM): the pure parts, no ESP-IDF, so
// tests/host/test_haptic.py checks them. The preset library, the step lists the lab plays (longer
// than the firmware's own patterns, and with an optional brake), the per-preset tune
// (strength / tempo / crisp stop) behind Edit's Update and Reset, the make-your-own builder,
// and the line each rating or save appends to /sdcard/puffs/haptics.log.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HL_MAX_STEPS     64
#define HL_PRESET_STEPS  32
#define HL_MAX_MS        2000   // same cap as the firmware's patterns
#define HL_MIN_STEP_MS   10     // every step but a brake (and a Click-length pulse)
#define HL_CLICK_LV      104    // Click: a light tap (7:46 PM: 80), 30 % stronger (owner, 16 Dec 10:03 PM)
#define HL_CLICK_MS      4      // Click: 6 ms (one cycle, 7:25 PM), then 30 % shorter (owner, 16 Dec 7:37 PM)

// Crisp stop: TOP_CFG1 has acceleration off, so OVERRIDE_VAL is signed and a short reverse drive
// after a pulse stops the mass ringing. About one half-period at 170 Hz. Untested on the bench
// first: tune these two numbers (or set HL_BRAKE_MS to 0 to drop the brake everywhere).
#define HL_BRAKE_LEVEL   (-100)
#define HL_BRAKE_MS      6
#define HL_BRAKE_MAX_MS  12

typedef struct { int16_t level; uint16_t ms; } hl_step_t;   // 0..127 drive, 0 pause, <0 brake
// sharp: the drive frequency against resonance, -50 (softest) .. 50 (crispest), 0 = resonance;
// it sits in what was padding, so the struct's size and layout are as before
typedef struct { uint8_t n; int8_t sharp; hl_step_t s[HL_MAX_STEPS]; } hl_seq_t;

typedef struct {
    const char *name, *sub;
    bool brake;                       // crisp stop on by default
    uint8_t n;
    hl_step_t s[HL_PRESET_STEPS];
} hl_preset_t;

// owner, 16 Dec 9:03 PM: renamed, no sections; code uses these
#define HL_CLICK "UI (every tap)"
#define HL_SILENT 0                   // preset 0 is the real Silent switch buzz (HAPTIC_SILENT_ON)
int hl_preset_count(void);
const hl_preset_t *hl_preset(int i);  // NULL out of range
int hl_preset_find(const char *name); // -1 if unknown

int hl_seq_ms(const hl_seq_t *q);
// 0 if safe to play, else a short reason
const char *hl_check(const hl_seq_t *q);
// a brake (level, ms) after every pulse: each drive step followed by a pause or the end.
// false (out untouched past what fits) if it would not fit in HL_MAX_STEPS.
bool hl_add_brake(const hl_seq_t *in, hl_seq_t *out, int level, int ms);

// ---- Edit: one tune per preset, saved; the default tune plays the preset exactly
typedef struct { uint8_t strength, tempo, brake, sharp; } hl_tune_t;   // 0..150 %, 50..200 %, 0/1, 0..100 (50 = resonance)
#define HL_STRENGTH_MAX 150
#define HL_TEMPO_MIN    50
#define HL_TEMPO_MAX    200
hl_tune_t hl_tune_default(const hl_preset_t *p);
bool hl_tune_is_default(const hl_preset_t *p, const hl_tune_t *t);
hl_tune_t hl_tune_clamp(hl_tune_t t);
// the preset as tuned: levels x strength (clamped to 127, a pulse never rounds to a pause),
// times x tempo (at least 10 ms; slowed no further than 2 s in all), then the brake if on
void hl_tune_apply(const hl_preset_t *p, const hl_tune_t *t, hl_seq_t *out);

// ---- Make your own
enum { HL_SHAPE_NONE, HL_SHAPE_FADE_IN, HL_SHAPE_FADE_OUT, HL_SHAPE_N };
typedef struct { uint8_t strength; uint16_t len, gap; uint8_t repeats, brake, shape, sharp; } hl_make_t;
#define HL_LEN_MIN 10
#define HL_LEN_MAX 500
#define HL_GAP_MIN 30
#define HL_GAP_MAX 400
#define HL_REP_MAX 6
#define HL_SHAPE_STEP_MS 20
hl_make_t hl_make_clamp(hl_make_t m);
// the pulses; returns how many repeats fit (fewer than asked when 2 s or 64 steps would be passed)
int hl_make_build(const hl_make_t *m, hl_seq_t *out);
// "3 × 30 ms, 80 ms apart" (UTF-8 ×), "1 × 120 ms"
void hl_make_caption(const hl_make_t *m, int repeats, char *buf, size_t n);

// one log line: "<when>\t<name>\t<steps>\t<strength>%\t<what>\n", steps as "110/20 0/60 -100/6"
int hl_log_line(char *buf, size_t n, const char *when, const char *name, const hl_seq_t *q,
                int strength_pct, const char *what);

// Morse-style glyph (owner, 16 Dec 6:26 PM): each run of non-zero steps is one pulse (its strength
// the run's top level, its length the run's ms): 30 ms or less a dot, longer a pill of the same
// height, wider the longer it is. Pauses are a fixed gap, 3x for 300 ms or more. A brighter shape is
// a stronger pulse. Small: the library cards; big: Feel, Edit and Make.
#define HL_DOT_MAX       32
#define HL_DOT_SHORT_MS  30
#define HL_DOT_LONG_GAP_MS 300
typedef struct { int16_t x, w; uint8_t opa; } hl_dot_t;   // opa 0..255
typedef struct { int16_t d, gap, cap; float px_ms; } hl_dot_style_t;
extern const hl_dot_style_t HL_DOTS_CARD, HL_DOTS_BIG;
int hl_dots(const hl_seq_t *q, const hl_dot_style_t *st, hl_dot_t *out, int max, int *width);

// ---- Sharpness (owner, 16 Dec 6:39 PM): the drive frequency for one pattern. 50 is resonance;
// 0 goes down to 120 Hz (softer, rounder), 100 up to 260 Hz (crisper). Off resonance the chip
// can't track or rapid-stop (datasheet 5.7.5), so such a pattern brakes with a short reverse pulse.
#define HL_SHARP_MID    50
#define HL_SHARP_LO_HZ  120
#define HL_SHARP_HI_HZ  260
// Volume feel test (owner, 17 Dec 9:52 AM), ramp: the n-th 1 % step of a drag buzzes at n x 10 %
// strength, full from the 10th on; the drag's first step is 1. Returns a level 0..127.
#define HL_RAMP_STEPS 10
int hl_ramp_level(int step);
// Volume feel: clicks waiting after a drag crossed `steps` more 1 % steps, at most `cap`
int hl_detent_pending(int pending, int steps, int cap);
// A detent tick (27 Dec 20:03, Music's ring): one per step crossed, played at once, or dropped if a buzz is still
// playing: never queued behind it. Clears what's pending either way.
enum { HL_DET_IDLE = 0, HL_DET_PLAY = 1, HL_DET_DROP = 2 };
int hl_detent_tick(int *pending, int busy);
// the Haptics app's Taps groups (owner, 17 Dec 9:30 AM mock-up): a preset's group, by name
enum { HL_GRP_UI, HL_GRP_SILENT, HL_GRP_MUSIC, HL_GRP_CHAT, HL_GRP_PURR, HL_GRP_N };
int hl_group(const char *name);
extern const char *const HL_GROUP_NAME[HL_GRP_N];
int hl_sharp_hz(int sharp_off, int res_hz);   // sharp_off -50..50 (hl_seq_t.sharp)

// ---- the chip's waveform memory (datasheet 5.8): 100 bytes holding the built-in presets as
// snippets (PWL bytes: RMP | TIME-1 << 4 | AMP, a step held TIME timebases of 5.44 ms; AMP is
// signed, 7 = 100 %) and one-frame sequences, so a stored preset plays with one command. Levels
// round to 7 steps and times to 5.44 ms; brakes are left out (the chip's rapid stop does them).
#define HL_WM_SIZE   100
#define HL_WM_TB_X100 544
int hl_wm_snippet(const hl_seq_t *q, uint8_t *out, int max);   // bytes, or -1 if over max
// with kick start (acceleration) on, memory amplitudes are unsigned 0..15 (15 = 100 %, Table 17)
// and MEM_DATA_SIGNED must be 0; off, signed with 7 = 100 %
void hl_wm_set_unsigned(bool u);
// presets in order while they fit: ids[i] = its sequence id, or -1. Returns the bytes used.
// The header's end pointers are register addresses (base + index; base is MEM_CTL1, 0x84), as
// SparkFun's driver writes them; the datasheet only says "location in the waveform memory".
int hl_wm_build(const hl_seq_t *seqs, int n, int base, uint8_t mem[HL_WM_SIZE], int8_t *ids);
int hl_wm_ms(const hl_seq_t *q);   // how long the stored version plays
uint32_t hl_seq_hash(const hl_seq_t *q);
