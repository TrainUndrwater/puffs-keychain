// Haptics: the pure parts (no ESP-IDF), so the host tests can check them.
//
// The motor is SparkFun's Qwiic Haptic Driver (ROB-17590): a Dialog/Renesas DA7280 driving a
// Jinlong G1040003D LRA (13.8 ohm, 170 Hz, 2.5 Vrms rated). Docs: project docs/haptic-da7280/.
// It sits on its own I2C bus on the 8-pin header (the board's I2C bus, GPIO14/15, isn't on the
// header), so it never shares a bus with touch, the IMU or the codecs.
#pragma once
#include <stdint.h>
#include <stddef.h>

#define DA7280_ADDR          0x4A
#define DA7280_CHIP_REV      0xBA   // CHIP_REV (0x00) reset value

// registers used (datasheet rev 3.0, section 6)
#define DA_CHIP_REV      0x00
#define DA_IRQ_EVENT1    0x03   // faults, write 1 to clear
#define DA_IRQ_STATUS1   0x06
#define DA_LRA_PER_H     0x0A
#define DA_LRA_PER_L     0x0B   // bits 6:0
#define DA_ACTUATOR1     0x0C   // ACTUATOR_NOMMAX
#define DA_ACTUATOR2     0x0D   // ACTUATOR_ABSMAX
#define DA_ACTUATOR3     0x0E   // IMAX, bits 4:0
#define DA_V2I_H         0x0F
#define DA_V2I_L         0x10
#define DA_TOP_CFG1      0x13
#define DA_TOP_CTL1      0x22   // OPERATION_MODE bits 2:0
#define DA_TOP_CTL2      0x23   // OVERRIDE_VAL

#define DA_MODE_INACTIVE 0
#define DA_MODE_DRO      1      // direct register override: we stream OVERRIDE_VAL
#define DA_MODE_RTWM     3      // a sequence from the chip's waveform memory
#define DA_SEQ_START     0x10   // TOP_CTL1 bit 4
#define DA_TOP_CFG2      0x14   // bit 4 MEM_DATA_SIGNED: 1 while acceleration is off (Table 37)
#define DA_TOP_CFG2_VAL  0x11   // signed memory data, FULL_BRAKE_THR at its reset 1
#define DA_SEQ_CTL2      0x28   // PS_SEQ_LOOP 7:4, PS_SEQ_ID 3:0
#define DA_MEM_CTL1      0x2C   // WAV_MEM_BASE_ADDR (0x84)
#define DA_MEM_CTL2      0x2D   // bit 7 WAV_MEM_LOCK: 1 = unlocked (writable)
#define DA_LRA_AVR_H     0x44   // LRA_PER_AVERAGE: the period frequency tracking measured
#define DA_LRA_AVR_L     0x45   // bits 6:0; period = 1333.32 ns x (128 H + L), as LRA_PER
#define DA_E_SEQ_FAULT   0x10   // IRQ_EVENT1 bit 4: bad sequence id or waveform memory
#define DA_CFG1_ACCEL    0x04   // active acceleration ("Kick start"): overdrive to ABSMAX at a pulse's start
#define DA_CFG1_BEMF     0x10
#define DA_STANDBY_EN    0x08   // TOP_CTL1 bit 3: between buzzes STANDBY (0.15 ms to output), not IDLE
#define DA_E_WARNING     0x20   // IRQ_EVENT1 bit 5: drive limited (with acceleration: clamped at ABSMAX)
#define DA_CALIB_IMP_H   0x11   // impedance = (4 H + L) x 62.5 mOhm (5.7.3)
#define DA_CALIB_IMP_L   0x12
#define DA_TOP_CFG4      0x16   // bit 7 V2I_FACTOR_FREEZE
#define DA_SEQ_CTL1      0x24   // bit 1 WAVEGEN_MODE (custom wave: a sine)
#define DA_ADC_VDD_H     0x2E   // VDD = (128 H + L) x 0.1831 mV (5.7.13)
#define DA_ADC_VDD_L     0x2F
#define DA_FRQ_PHASE_H   0x48   // DELAY_H
#define DA_FRQ_PHASE_L   0x49   // bit 7 DELAY_FREEZE, 2:0 DELAY_SHIFT_L
#define DA_CFG1_AMP_PID  0x01   // amplitude PID ("Steady strength"): off unless switched on
#define DA_CFG1_TRACKING 0x0E   // FREQ_TRACK | ACCELERATION | RAPID_STOP: all off to drive off resonance

// TOP_CFG1 (bits, Linux da7280.c: 0 AMP_PID, 1 RAPID_STOP, 2 ACCELERATION, 3 FREQ_TRACK, 4 BEMF_SENSE,
// 5 ACTUATOR_TYPE 0 = LRA). The owner, 16 Dec 6:35 PM: the motor is held firm, so frequency tracking
// is on (SparkFun's guide had it off for a squeezed board, which can't find resonance and faults),
// and with it the chip's own rapid stop, which a pattern asking for a crisp stop turns on for its
// length (haptic.c). Active acceleration (0x04) was tried the same evening: every pattern ended
// with E_WARNING (0x20, the drive limit), so it stays off and OVERRIDE_VAL keeps its signed range
// of ACTUATOR_ABSMAX. Amplitude PID stays off: the datasheet (5.7.4) says LRAs don't need it.
#define DA_TOP_CFG1_VAL  0x18
#define DA_CFG1_RAPID_STOP 0x02

typedef struct {
    float nom_vrms;     // ACTUATOR_NOMMAX
    float abs_vpeak;    // ACTUATOR_ABSMAX
    float imax_ma;
    float ohms;
    float freq_hz;
} haptic_motor_t;

// SparkFun's tested settings for the G1040003D that ships on the board (their library's defaultMotor)
extern const haptic_motor_t HAPTIC_G1040003D;

typedef struct { uint8_t reg, val; } haptic_reg_t;

// datasheet formulas (1)-(9)
uint8_t  da_nommax(float v);
uint8_t  da_absmax(float v);
uint8_t  da_imax(float ma);
uint16_t da_v2i(float ohms, uint8_t imax);
uint16_t da_lra_per(float hz);
// the chip's own readings (17 Dec): -1 = no reading. ADC_VDD keeps its reset value 0x7FFF (6.0 V) until
// the chip samples during playback; CALIB_IMP keeps 0 until it measures at a playback start (5.7.3)
int da_vdd_mv(uint8_t h, uint8_t l);
int da_imp_mohm(uint8_t h, uint8_t l);

// The writes that set the chip up for this motor, in order. Returns how many (<= max).
size_t haptic_config_regs(const haptic_motor_t *m, haptic_reg_t *out, size_t max);

// ---- patterns: a few drive steps, each a level (0..127 = 0..100 % of ABSMAX) held for ms
typedef struct { uint8_t level; uint16_t ms; } haptic_step_t;

typedef enum {
    HAPTIC_TAP = 0,      // one crisp tick
    HAPTIC_SILENT_ON,    // Silent turned on: two firm taps, like a phone's silent switch
    HAPTIC_SILENT_OFF,   // Silent turned off: one light tap
    HAPTIC_ANSWER,       // the reply is ready (soft-then-firm "da-dum")
    HAPTIC_LISTEN,       // the mic opened
    HAPTIC_ERROR,        // three quick buzzes
    HAPTIC_ALERT,        // a watch matched: two long pulses
    HAPTIC_TEST,         // half a second at full strength (the device test's IMU check)
    HAPTIC_COUNT
} haptic_id_t;

#define HAPTIC_MAX_STEPS   8
#define HAPTIC_MAX_MS      2000   // no pattern buzzes longer than this
#define HAPTIC_MIN_STEP_MS 10     // shorter than ~2 LRA half-periods can't be felt

typedef struct {
    const char *name;
    uint8_t n;
    haptic_step_t steps[HAPTIC_MAX_STEPS];
} haptic_pattern_t;

const haptic_pattern_t *haptic_pattern(int id);   // NULL if out of range
int haptic_find(const char *name);                // -1 if unknown
// Whether a tap's buzz may play (16 Dec 10:21 PM): never while a buzz is playing or queued (it would cut
// it short), once per 80 ms. In the Haptics app too (20 Dec 7:01 PM: all button taps): what plays a
// pattern of its own there is marked UI_PRESS_OWN_HAPTIC
int haptic_tap_ok(int busy, long long now_us, long long last_us);
// Does this haptic_click play the tap buzz (20 Dec)? Only the every-tap click ("tap"); detents, ticks
// and text ticks stay Selection
int haptic_click_is_buzz(const char *as);
// The quick ones (every tap, a slider's detents, text ticks, the click): up to dozens a second, so they never write to
// the SD card. battery.log's minute tick counts them (20 Dec: each tap's buzz wrote a line, the motor busy meanwhile)
int haptic_quick(const char *name);
// Did a buzz go wrong? 0 no, 'c' cut short by a newer one, 'f' the chip's fault bits, 's' over 20 ms longer than asked
int haptic_buzz_odd(int done, int n, int want_ms, int took_ms, int fault);
// The minute's count (27 Dec 20:04: 8 buzzes an I2C timeout dropped showed as "cut", the summary saying 0 dropped):
// 'd' a buzz the bus dropped comes first, else as haptic_buzz_odd
int haptic_buzz_kind(int done, int n, int want_ms, int took_ms, int fault, int dropped);
// One tap, one buzz (owner, 20 Dec 1:49 PM: Messages taps felt hard and long, then short): for
// HAPTIC_TAP_QUIET_US after a tap's buzz no other buzz starts (a mic tap's equalizer Thinking, a text tick)
#define HAPTIC_TAP_QUIET_US 300000
int haptic_quiet_after_tap(long long now_us, long long tap_us);
int haptic_pattern_ms(const haptic_pattern_t *p);
// 0 if the pattern is safe to play, or a short reason
const char *haptic_pattern_check(const haptic_pattern_t *p);

// a level scaled by the strength setting (0..100 %), clamped to 0..127
uint8_t haptic_scale(uint8_t level, int strength_pct);

// ---- where the motor is: every ordered (SDA, SCL) pair of the header GPIOs, the planned one first.
// Probing them all means swapped or one-hole-off wires still work.
typedef struct { int8_t sda, scl; } haptic_pins_t;
size_t haptic_pin_candidates(haptic_pins_t *out, size_t max);

// fault bits in IRQ_EVENT1 worth reporting (over-current, actuator, warning, sequence)
#define DA_FAULT_MASK 0xF0
// ...and those that mean something broke: E_WARNING alone is the drive held at the motor's rated ceiling, which every
// tap at strength 100 does (20 Dec 9:07 PM: 5 of 6 good taps were logged as faults)
#define DA_BROKEN_MASK (DA_FAULT_MASK & ~DA_E_WARNING)

// the boot probe (17 Dec 8:20 AM): tries, the wait between them, the clocks that free a stuck bus
#define HAPTIC_PROBE_TRIES 3
#define HAPTIC_PROBE_GAP_MS 50
#define HAPTIC_RECOVER_CLOCKS 9
