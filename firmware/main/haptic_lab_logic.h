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
#define HL_MIN_STEP_MS   10     // every step but a brake

// Crisp stop: TOP_CFG1 has acceleration off, so OVERRIDE_VAL is signed and a short reverse drive
// after a pulse stops the mass ringing. About one half-period at 170 Hz. Untested on the bench
// first: tune these two numbers (or set HL_BRAKE_MS to 0 to drop the brake everywhere).
#define HL_BRAKE_LEVEL   (-100)
#define HL_BRAKE_MS      6
#define HL_BRAKE_MAX_MS  12

typedef struct { int16_t level; uint16_t ms; } hl_step_t;   // 0..127 drive, 0 pause, <0 brake
typedef struct { uint8_t n; hl_step_t s[HL_MAX_STEPS]; } hl_seq_t;

typedef struct {
    const char *name, *sub;
    bool brake;                       // crisp stop on by default
    uint8_t n;
    hl_step_t s[HL_PRESET_STEPS];
} hl_preset_t;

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
typedef struct { uint8_t strength, tempo, brake; } hl_tune_t;   // 0..150 %, 50..200 %, 0/1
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
typedef struct { uint8_t strength; uint16_t len, gap; uint8_t repeats, brake, shape; } hl_make_t;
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
