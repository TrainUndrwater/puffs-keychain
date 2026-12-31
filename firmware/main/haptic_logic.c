// haptic_logic.c: register maths, the pattern table and the pin list (see haptic_logic.h)
#include "haptic_logic.h"
#include <string.h>

const haptic_motor_t HAPTIC_G1040003D = {
    .nom_vrms = 2.106f, .abs_vpeak = 2.26f, .imax_ma = 165.4f, .ohms = 13.8f, .freq_hz = 170.0f,
};

// Limits round down (never over the motor's rating), with a small epsilon so 18.9999 from float
// maths isn't floored to 18 (caught by tests/host/test_haptic.py: IMAX for 165.4 mA is exactly 19).
#define FLOOR_EPS 1e-3f
static uint8_t clamp_u8(float x) { x += FLOOR_EPS; return x <= 0 ? 0 : x >= 255 ? 255 : (uint8_t)x; }

uint8_t da_nommax(float v) { return clamp_u8(v / 23.4e-3f); }
uint8_t da_absmax(float v) { return clamp_u8(v / 23.4e-3f); }
uint8_t da_imax(float ma)
{
    float x = (ma - 28.6f) / 7.2f + FLOOR_EPS;
    return x <= 0 ? 0 : x >= 31 ? 31 : (uint8_t)x;
}
uint16_t da_v2i(float ohms, uint8_t imax) { return (uint16_t)(ohms * (imax + 4) / 1.6104f + 0.5f); }
uint16_t da_lra_per(float hz)
{
    float p = 1.0f / (hz * 1333.32e-9f) + 0.5f;   // rounded
    return p >= 32767 ? 32767 : (uint16_t)p;       // 15 bits
}

size_t haptic_config_regs(const haptic_motor_t *m, haptic_reg_t *out, size_t max)
{
    uint8_t imax = da_imax(m->imax_ma);
    uint16_t v2i = da_v2i(m->ohms, imax);
    uint16_t per = da_lra_per(m->freq_hz);
    const haptic_reg_t regs[] = {
        { DA_TOP_CTL1, DA_MODE_INACTIVE },        // datasheet 5.6.2: set up while inactive
        { DA_TOP_CFG1, DA_TOP_CFG1_VAL },          // LRA, no tracking (see the header)
        { DA_ACTUATOR1, da_nommax(m->nom_vrms) },
        { DA_ACTUATOR2, da_absmax(m->abs_vpeak) },
        { DA_ACTUATOR3, imax },                    // V2I depends on IMAX: IMAX first
        { DA_V2I_H, (uint8_t)(v2i >> 8) },
        { DA_V2I_L, (uint8_t)(v2i & 0xFF) },
        { DA_LRA_PER_H, (uint8_t)(per >> 7) },
        { DA_LRA_PER_L, (uint8_t)(per & 0x7F) },
        { DA_TOP_CTL2, 0 },
        { DA_IRQ_EVENT1, 0xFF },                   // clear anything left from power-up
    };
    size_t n = sizeof(regs) / sizeof(regs[0]);
    if (n > max) n = max;
    memcpy(out, regs, n * sizeof(regs[0]));
    return n;
}

// Patterns. Levels are out of 127. The LRA rings on for ~20 ms after the drive stops (rapid stop
// is off), so gaps under ~50 ms blur two taps into one.
static const haptic_pattern_t PATTERNS[HAPTIC_COUNT] = {
    [HAPTIC_TAP]        = { "tap",        1, { { 127, 20 } } },
    [HAPTIC_SILENT_ON]  = { "silent_on",  3, { { 127, 25 }, { 0, 70 }, { 127, 25 } } },   // crisper (16 Dec 6:00 PM); haptic.c plays the Haptics app's tuned version, with its brake
    [HAPTIC_SILENT_OFF] = { "silent_off", 1, { { 90, 30 } } },
    [HAPTIC_ANSWER]     = { "answer",     3, { { 70, 25 }, { 0, 70 }, { 127, 35 } } },
    [HAPTIC_LISTEN]     = { "listen",     1, { { 100, 18 } } },
    [HAPTIC_ERROR]      = { "error",      5, { { 127, 30 }, { 0, 50 }, { 127, 30 }, { 0, 50 }, { 127, 30 } } },
    [HAPTIC_ALERT]      = { "alert",      3, { { 127, 120 }, { 0, 100 }, { 127, 120 } } },
    [HAPTIC_TEST]       = { "test",       1, { { 127, 500 } } },
};

const haptic_pattern_t *haptic_pattern(int id)
{
    return id >= 0 && id < HAPTIC_COUNT ? &PATTERNS[id] : NULL;
}

int haptic_find(const char *name)
{
    for (int i = 0; i < HAPTIC_COUNT; i++)
        if (name && PATTERNS[i].name && !strcmp(name, PATTERNS[i].name)) return i;
    return -1;
}

int haptic_pattern_ms(const haptic_pattern_t *p)
{
    int ms = 0;
    for (int i = 0; p && i < p->n && i < HAPTIC_MAX_STEPS; i++) ms += p->steps[i].ms;
    return ms;
}

const char *haptic_pattern_check(const haptic_pattern_t *p)
{
    if (!p || !p->name || !p->name[0]) return "no name";
    if (p->n == 0 || p->n > HAPTIC_MAX_STEPS) return "step count";
    if (p->steps[0].level == 0) return "starts silent";
    if (p->steps[p->n - 1].level == 0) return "ends silent";
    for (int i = 0; i < p->n; i++) {
        if (p->steps[i].level > 127) return "level over 127";
        if (p->steps[i].ms < HAPTIC_MIN_STEP_MS) return "step too short to feel";
    }
    if (haptic_pattern_ms(p) > HAPTIC_MAX_MS) return "too long";
    return 0;
}

uint8_t haptic_scale(uint8_t level, int strength_pct)
{
    if (strength_pct < 0) strength_pct = 0;
    if (strength_pct > 100) strength_pct = 100;
    int v = (level * strength_pct + 50) / 100;
    return v > 127 ? 127 : (uint8_t)v;
}

size_t haptic_pin_candidates(haptic_pins_t *out, size_t max)
{
    // the wiring guide: blue (SDA) on GPIO17, yellow (SCL) on GPIO18. Then the swap, then the
    // neighbour GPIO16 in case the strip sits one hole over. Never 43/44 (UART0 console).
    static const haptic_pins_t c[] = {
        { 17, 18 }, { 18, 17 }, { 16, 17 }, { 17, 16 }, { 16, 18 }, { 18, 16 },
    };
    size_t n = sizeof(c) / sizeof(c[0]);
    if (n > max) n = max;
    memcpy(out, c, n * sizeof(c[0]));
    return n;
}

int haptic_tap_ok(int busy, long long now_us, long long last_us)
{
    return !busy && now_us - last_us >= 80000;
}

int da_vdd_mv(uint8_t h, uint8_t l)
{
    int raw = h * 128 + (l & 0x7F);              // 5.7.13: 0.1831 mV a step
    if (raw == 0x7FFF || raw == 0) return -1;    // the reset value, or the ADC at rest
    return (int)(raw * 0.1831f + 0.5f);
}
int da_imp_mohm(uint8_t h, uint8_t l)
{
    int raw = h * 4 + (l & 3);                   // 5.7.3: 62.5 mOhm a step
    if (raw == 0) return -1;                     // never measured
    return raw * 625 / 10;
}

int haptic_click_is_buzz(const char *as)
{
    return as && !strcmp(as, "tap");
}

int haptic_quick(const char *name)
{
    static const char *const Q[] = { "tap", "detent", "text", "micro", "UI (every tap)" };   // (the last: HL_CLICK)
    for (unsigned i = 0; name && i < sizeof(Q) / sizeof(Q[0]); i++) if (!strcmp(name, Q[i])) return 1;
    return 0;
}

int haptic_buzz_odd(int done, int n, int want_ms, int took_ms, int fault)
{
    return fault ? 'f' : done < n ? 'c' : took_ms > want_ms + 20 ? 's' : 0;
}
int haptic_buzz_kind(int done, int n, int want_ms, int took_ms, int fault, int dropped)
{
    return dropped ? 'd' : haptic_buzz_odd(done, n, want_ms, took_ms, fault);
}

int haptic_quiet_after_tap(long long now_us, long long tap_us)
{
    return tap_us > 0 && now_us - tap_us < HAPTIC_TAP_QUIET_US;
}
