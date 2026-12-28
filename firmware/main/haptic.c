// haptic.c: the DA7280 on its own I2C bus (see haptic.h). Patterns are streamed in DRO mode:
// the task writes each step's level to OVERRIDE_VAL and waits its time.
#include "esp_attr.h"   // EXT_RAM_BSS_ATTR
#include "haptic.h"
#include "esp_timer.h"
#include "sprites.h"
#include <stdint.h>
#include "screen_pass.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs.h"
#include "haptic_lab_logic.h"
#include "audio.h"
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "storage.h"
#include "haptic_event.h"
#include "use_log.h"

static void haptic_log_serial(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    esp_log_writev(ESP_LOG_INFO, "event", fmt, ap);
    va_end(ap);
    esp_log_write(ESP_LOG_INFO, "event", "\n");
}

static const char *TAG = "haptic";

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static QueueHandle_t s_q;
static volatile bool s_busy;
static volatile uint32_t s_quick;   // quick buzzes played (haptic_quick)
uint32_t haptic_quick_count(void) { return s_quick; }
static haptic_tally_t s_tally;
static portMUX_TYPE s_tally_mux = portMUX_INITIALIZER_UNLOCKED;
#define TALLY(f) do { portENTER_CRITICAL(&s_tally_mux); s_tally.f++; portEXIT_CRITICAL(&s_tally_mux); } while (0)
void haptic_skipped(void) { TALLY(skipped); }
bool haptic_tally_take(haptic_tally_t *out)
{
    portENTER_CRITICAL(&s_tally_mux);
    *out = s_tally;
    s_tally = (haptic_tally_t){ 0 };
    portEXIT_CRITICAL(&s_tally_mux);
    return out->named || out->cut || out->slow || out->fault || out->skipped || out->dropped;
}
static int s_sda = -1, s_scl = -1, s_strength = 100, s_played, s_faults;
static esp_err_t wr(uint8_t reg, uint8_t val);
static uint8_t rd(uint8_t reg);

// ---- resonance (owner, 16 Dec 6:39 PM). Frequency tracking measures the motor's real period on
// every buzz (LRA_PER_AVERAGE); it is saved, and from the next boot the chip starts from it
// instead of the datasheet's 170 Hz. Anything outside 150-190 Hz is a bad reading and ignored.
#define RES_LO_HZ 150
#define RES_HI_HZ 190
static int s_res_per, s_res_meas, s_chip = HAPTIC_CHIP_DEFAULT;
static bool s_res_saved;
#define REMEASURE_SLOT (-2)
// TOP_CFG1 at rest: tracking on or off (Chip features), amplitude PID if asked for
static uint8_t cfg_base(void)
{
    uint8_t c = DA_TOP_CFG1_VAL;
    if (!(s_chip & HAPTIC_CHIP_TRACKING)) c &= ~DA_CFG1_TRACKING;
    else if (s_chip & HAPTIC_CHIP_KICK) c |= DA_CFG1_ACCEL;   // acceleration needs tracking
    if (s_chip & HAPTIC_CHIP_PID) c |= DA_CFG1_AMP_PID;
    return c;
}
// ---- kick start (owner, 16 Dec 7:09 PM: "As long as it's within the bounds"). The chip overdrives
// a pulse's start up to ABSMAX, which is already the G1040003D's rated 2.26 V peak (haptic_logic.c):
// there is no higher ceiling inside the rating. E_WARNING then means "held at the ceiling", not a
// fault; a pattern that raises it is remembered and plays without the kick from then on.
#define NO_KICK_MAX 16
static uint32_t s_no_kick[NO_KICK_MAX];
static int s_no_kick_n, s_limited, s_vdd_mv = -1;   // VDD: the chip only reports it while driving
static bool no_kick(uint32_t h)
{
    for (int i = 0; i < s_no_kick_n; i++) if (s_no_kick[i] == h) return true;
    return false;
}
// ---- smooth drive (custom wave mode, 5.7.6): a sine in place of the chip's default drive; tracking,
// BEMF sensing, acceleration, rapid stop and PID all off while it plays, then put back
static uint8_t s_seq_ctl1, s_cfg4, s_ph_h, s_ph_l;
static bool s_smooth_on;   // left on by a buzz an I2C timeout ended: put back before the next one
static void smooth(bool on)
{
    s_smooth_on = on;
    wr(DA_TOP_CFG4, on ? (s_cfg4 | 0x80) : s_cfg4);
    wr(DA_FRQ_PHASE_H, on ? 0 : s_ph_h);
    wr(DA_FRQ_PHASE_L, on ? 0x80 : s_ph_l);
    wr(DA_SEQ_CTL1, on ? (s_seq_ctl1 | 0x02) : s_seq_ctl1);
}
static int per_hz(int per) { return per > 0 ? (int)(1e9f / (per * 1333.32f) + 0.5f) : 0; }
static int hz_per(int hz) { return (int)(1e9f / (hz * 1333.32f) + 0.5f); }
#define HAPTIC_CASE_PER 4740   // LRA_PER measured in the closed case, 17 Dec 11:42 AM (3 runs: 4722, 4740, 4740)
static void set_per(int per) { wr(DA_LRA_PER_H, (uint8_t)(per >> 7)); wr(DA_LRA_PER_L, (uint8_t)(per & 0x7F)); }
static void res_measure(bool force)
{
    int per = rd(DA_LRA_AVR_H) << 7 | (rd(DA_LRA_AVR_L) & 0x7F), hz = per_hz(per);
    if (hz < RES_LO_HZ || hz > RES_HI_HZ) return;
    s_res_meas = per;
    int d = per - s_res_per;
    if (!force && (d < 0 ? -d : d) * 100 < s_res_per) return;   // within 1 % of what's in use: nothing to save
    s_res_saved = true;
    s_res_per = per;
    set_per(per);
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) { nvs_set_u16(n, "lra_per2", (uint16_t)per); nvs_commit(n); nvs_close(n); }
    ESP_LOGI(TAG, "resonance measured %d Hz (LRA_PER %d), saved", hz, per);
}

// ---- the chip's waveform memory: the built-in presets as they come, so a stored one plays with
// one command (RTWM) and not 2-20 register writes. Only at full strength and resonance; anything
// else, or any fault from the memory, plays the step list (DRO) as before.
#define WM_MAX 16
static int s_wm_n = -1, s_wm_plays;
static bool s_wm_unsigned;   // what the memory was written for: kick start on (unsigned) or off
static uint32_t s_wm_hash[WM_MAX];
static uint16_t s_wm_ms[WM_MAX];
static void wm_load(void)
{
    EXT_RAM_BSS_ATTR static hl_seq_t seqs[WM_MAX];   // 4 KB: not on the stack, and in PSRAM (19 Dec: internal RAM)
    int8_t ids[WM_MAX];
    int n = 0;
    for (int i = 0; i < hl_preset_count() && n < WM_MAX; i++) {
        hl_tune_t t = hl_tune_default(hl_preset(i));
        hl_tune_apply(hl_preset(i), &t, &seqs[n++]);
    }
    int base = rd(DA_MEM_CTL1);
    uint8_t mem[1 + HL_WM_SIZE];
    s_wm_unsigned = (s_chip & HAPTIC_CHIP_KICK) && (s_chip & HAPTIC_CHIP_TRACKING);
    hl_wm_set_unsigned(s_wm_unsigned);
    s_wm_n = -1;
    int used = hl_wm_build(seqs, n, base, mem + 1, ids);
    wr(DA_TOP_CFG2, s_wm_unsigned ? (DA_TOP_CFG2_VAL & ~0x10) : DA_TOP_CFG2_VAL);   // MEM_DATA_SIGNED follows acceleration
    wr(DA_MEM_CTL2, 0x80);   // unlocked
    mem[0] = (uint8_t)base;
    uint8_t back[HL_WM_SIZE];
    if (i2c_master_transmit(s_dev, mem, sizeof(mem), 50) != ESP_OK ||
        i2c_master_transmit_receive(s_dev, mem, 1, back, HL_WM_SIZE, 50) != ESP_OK || memcmp(back, mem + 1, HL_WM_SIZE)) {
        ESP_LOGW(TAG, "waveform memory: write didn't read back, presets play step by step");
        return;
    }
    s_wm_n = 0;
    for (int i = 0; i < n; i++) {
        if (ids[i] < 0) continue;
        s_wm_hash[(int)ids[i]] = hl_seq_hash(&seqs[i]);
        s_wm_ms[(int)ids[i]] = (uint16_t)hl_wm_ms(&seqs[i]);
        s_wm_n++;
    }
    ESP_LOGI(TAG, "waveform memory: %d of %d presets stored (%d of %d bytes, base 0x%02x)", s_wm_n, n, used, HL_WM_SIZE, base);
}
static int wm_find(const hl_seq_t *q)
{
    if (s_strength != 100 || q->sharp || !(s_chip & HAPTIC_CHIP_MEMORY) || (s_chip & HAPTIC_CHIP_SMOOTH)) return -1;
    bool kick = (s_chip & HAPTIC_CHIP_KICK) && (s_chip & HAPTIC_CHIP_TRACKING);
    if (kick && no_kick(hl_seq_hash(q))) return -1;   // played kick-less, step by step
    static bool loaded;   // memory off by default: written the first time it is switched on
    if (!loaded) { loaded = true; wm_load(); }
    else if (s_wm_n >= 0 && kick != s_wm_unsigned) wm_load();   // the kick switch changed: rewrite the memory
    if (s_wm_n <= 0) return -1;
    uint32_t h = hl_seq_hash(q);
    for (int i = 0; i < s_wm_n; i++) if (s_wm_hash[i] == h) return i;
    return -1;
}

// I2C failures and time in I2C during the buzz under way
static volatile int s_i2c_fail, s_i2c_n;
static volatile int64_t s_i2c_us, s_i2c_max_us;
static volatile int s_i2c_err, s_i2c_reg, s_i2c_lines, s_i2c_fails_boot;   // the buzz's first failure: code, register, SDA/SCL
static int s_sda_pin = -1, s_scl_pin = -1;
// NACK or timeout (26 Dec: slow taps with ESP_ERR_INVALID_STATE, which IDF 5.5 returns for both). Told apart by
// time: a NACK, or the chip's own SCL/arbitration flag, ends the transfer in well under 1 ms; a failure that
// took 5 ms or more is the driver waiting out its 20 ms timeout (two ticks at least) with no answer.
#define I2C_WAITED_US 5000
static volatile int s_i2c_nack, s_i2c_tmo, s_i2c_last_kind, s_i2c_last_ms, s_amp_ms_ago;   // kind: 'n' or 't'
// One I2C timeout ends the buzz (26 Dec 20:28: a 9 ms detent took 210 ms, ten 20 ms timeouts in a row, the driver
// resetting the controller before each). From the first one no transfer is tried until the buzz is over; then one
// stop write, not retried, and the rest of the buzz skipped. A missing click beats a late or long one.
static volatile bool s_guard, s_i2c_dead, s_left_dirty;   // dirty: period/config/smooth not put back
static volatile int s_dead_reg;
static int64_t s_guard_t0;
static void buzz_guard_on(void)
{
    s_i2c_dead = false;
    s_guard_t0 = esp_timer_get_time();
    s_guard = true;
}
static void buzz_start_note(void)   // a buzz begins: its own I2C counts, and the amplifier as it starts
{
    s_i2c_fail = s_i2c_n = s_i2c_nack = s_i2c_tmo = s_i2c_last_kind = 0;
    s_i2c_us = s_i2c_max_us = 0;
    s_amp_ms_ago = audio_amp_on_ms_ago();
}
static void i2c_note(int64_t t, esp_err_t e, uint8_t reg)
{
    int64_t d = esp_timer_get_time() - t;
    s_i2c_n++;
    s_i2c_us += d;
    if (d > s_i2c_max_us) s_i2c_max_us = d;
    if (e == ESP_OK) return;
    if (d >= I2C_WAITED_US) { s_i2c_tmo++; s_i2c_last_kind = 't'; } else { s_i2c_nack++; s_i2c_last_kind = 'n'; }
    if (s_i2c_last_kind == 't' && s_guard && !s_i2c_dead) { s_i2c_dead = true; s_dead_reg = reg; }   // ends the buzz
    s_i2c_last_ms = (int)(d / 1000);
    int lines = s_sda_pin >= 0 ? gpio_get_level(s_sda_pin) << 1 | gpio_get_level(s_scl_pin) : -1;
    if (!s_i2c_fail++) { s_i2c_err = e; s_i2c_reg = reg; s_i2c_lines = lines; }
    if (!s_i2c_fails_boot++)   // the first since boot, with how long the keychain had been up
        use_log("haptic I2C: first failure since boot at %d s up: %s (0x%x) on register 0x%02x after %d ms, SDA %d SCL %d",
                (int)(esp_timer_get_time() / 1000000), esp_err_to_name(e), e, reg, (int)(d / 1000), lines >> 1 & 1, lines & 1);
}
static esp_err_t wr(uint8_t reg, uint8_t val)
{
    if (s_guard && s_i2c_dead) return ESP_ERR_TIMEOUT;   // this buzz already had its timeout: not tried
    uint8_t b[2] = { reg, val };
    int64_t t = esp_timer_get_time();
    esp_err_t e = i2c_master_transmit(s_dev, b, 2, 20);
    i2c_note(t, e, reg);
    return e;
}
static uint8_t rd(uint8_t reg)
{
    uint8_t v = 0;
    if (s_guard && s_i2c_dead) return 0;
    int64_t t = esp_timer_get_time();
    esp_err_t e = i2c_master_transmit_receive(s_dev, &reg, 1, &v, 1, 20);
    i2c_note(t, e, reg);
    return e == ESP_OK ? v : 0;
}

// one bus on these pins with the chip answering at 0x4A, or nothing left behind
static bool try_pins(int sda, int scl)
{
    i2c_master_bus_config_t bc = {
        .i2c_port = -1,                      // any free controller (the BSP holds the other one)
        .sda_io_num = sda,
        .scl_io_num = scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,   // the SparkFun board has 4.7 k pull-ups too
    };
    if (i2c_new_master_bus(&bc, &s_bus) != ESP_OK) { s_bus = NULL; return false; }
    if (i2c_master_probe(s_bus, DA7280_ADDR, 20) == ESP_OK) { s_sda_pin = sda; s_scl_pin = scl; return true; }
    i2c_del_master_bus(s_bus);
    s_bus = NULL;
    return false;
}

// Frees a bus a half-done transfer left stuck (17 Dec 8:20 AM: "no haptic motor found" right after a
// flash, found on the next reset): a reset or flash can cut a transfer mid-byte while the DA7280 keeps
// its power, and it then holds SDA low. Nine clocks let it finish the byte, then a STOP.
static void bus_recover(int sda, int scl)
{
    gpio_config_t g = { .pin_bit_mask = (1ULL << sda) | (1ULL << scl), .mode = GPIO_MODE_INPUT_OUTPUT_OD,
                        .pull_up_en = GPIO_PULLUP_ENABLE };
    gpio_config(&g);
    gpio_set_level(sda, 1);
    for (int i = 0; i < HAPTIC_RECOVER_CLOCKS; i++) {
        gpio_set_level(scl, 0); esp_rom_delay_us(5);
        gpio_set_level(scl, 1); esp_rom_delay_us(5);
    }
    gpio_set_level(sda, 0); esp_rom_delay_us(5);   // STOP: SDA rises while SCL is high
    gpio_set_level(scl, 1); esp_rom_delay_us(5);
    gpio_set_level(sda, 1); esp_rom_delay_us(5);
    gpio_reset_pin(sda);
    gpio_reset_pin(scl);
}

// After the 9 clocks, a general-call software reset (address 0x00, then 0x06), for a chip that lets the
// lines rest high but NACKs its address (GF, 17 Dec 1:11 PM: three boots like that, only a power-cycle
// helped). The bus is the motor's own, so nothing else hears it; a chip that ignores general calls NACKs it.
static void bus_general_reset(int sda, int scl)
{
    i2c_master_bus_config_t bc = { .i2c_port = -1, .sda_io_num = sda, .scl_io_num = scl,
                                   .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
                                   .flags.enable_internal_pullup = true };
    i2c_master_bus_handle_t b;
    if (i2c_new_master_bus(&bc, &b) != ESP_OK) return;
    i2c_device_config_t dc = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x00, .scl_speed_hz = 100000 };
    i2c_master_dev_handle_t d;
    if (i2c_master_bus_add_device(b, &dc, &d) == ESP_OK) {
        uint8_t rst = 0x06;
        esp_err_t e = i2c_master_transmit(d, &rst, 1, 20);
        ESP_LOGI(TAG, "general-call reset: %s", e == ESP_OK ? "acknowledged" : "no answer");
        i2c_master_bus_rm_device(d);
    }
    i2c_del_master_bus(b);
}

// Before any esp_restart (a flash's OTA, a reboot): the DA7280 keeps its power through the ESP's reset,
// so leave it idle (DRO 0, inactive, standby) and never mid-buzz or mid-transfer. Not on a panic: the
// panic path can't take the bus lock.
static void haptic_shutdown(void)
{
    if (!s_dev) return;
    wr(DA_TOP_CTL2, 0);
    wr(DA_TOP_CTL1, DA_MODE_INACTIVE | DA_STANDBY_EN);
}

// half a cycle at the saved resonance, in microseconds (LRA_PER counts 1333.32 ns): 3.16 ms at 158 Hz
static int brake_us(void) { return (int)(s_res_per * 1.33332f / 2.0f + 0.5f); }
static void drive_off(void)
{
    wr(DA_TOP_CTL2, 0);
    wr(DA_TOP_CTL1, DA_MODE_INACTIVE | DA_STANDBY_EN);   // standby, not idle: the next buzz starts in 0.15 ms
}

// A buzz never runs on past its plan
// The esp_timer task (priority 22, the other core)
// stops the motor at plan + HAPTIC_WD_SLACK_MS if this task hasn't; the buzz then ends where it is.
#define HAPTIC_WD_SLACK_MS 40
static esp_timer_handle_t s_wd;
static volatile bool s_wd_fired, s_wd_card;
static volatile int s_wd_at_ms, s_wd_tries;
static volatile uint32_t s_buzz_n;    // each buzz its number: a late watchdog never stops the next one
static void wd_cb(void *arg)
{
    // esp_timer's task: never block it. A short I2C timeout (the bus lock included); missed: again 5 ms later
    if ((uint32_t)(uintptr_t)arg != s_buzz_n) return;
    if (!s_wd_fired) s_wd_card = sprites_reading();
    s_wd_fired = true;
    bool ok = i2c_master_transmit(s_dev, (const uint8_t[]){ DA_TOP_CTL2, 0 }, 2, 2) == ESP_OK &&
              i2c_master_transmit(s_dev, (const uint8_t[]){ DA_TOP_CTL1, DA_MODE_INACTIVE | DA_STANDBY_EN }, 2, 2) == ESP_OK;
    if (!ok && ++s_wd_tries < 6) esp_timer_start_once(s_wd, 5000);
}
static void wd_arm(int plan_ms)   // plan: this buzz's own steps, so a long pattern keeps its full length
{
    s_wd_fired = s_wd_card = false;
    s_wd_tries = 0;
    s_wd_at_ms = plan_ms + HAPTIC_WD_SLACK_MS;
    uint32_t n = ++s_buzz_n;
    if (s_wd) { esp_timer_stop(s_wd); esp_timer_delete(s_wd); s_wd = NULL; }
    const esp_timer_create_args_t a = { .callback = wd_cb, .arg = (void *)(uintptr_t)n, .name = "haptic_wd" };
    if (esp_timer_create(&a, &s_wd) != ESP_OK) { s_wd = NULL; return; }
    esp_timer_start_once(s_wd, (uint64_t)s_wd_at_ms * 1000);
}
static void wd_disarm(void) { s_buzz_n++; if (s_wd) esp_timer_stop(s_wd); }   // (its number moves on: a callback already running does nothing)

// One step list (the firmware's patterns and the Haptics lab's alike). Every level goes through
// the strength setting. A negative step marks a crisp stop (hl_add_brake): the chip's own rapid
// stop does the braking now (owner, 16 Dec 6:35 PM), so the step drives nothing and the pattern
// plays with RAPID_STOP_EN on.
static uint8_t drive_val(int level, bool reverse)
{
    if (level < 0 && reverse) return (uint8_t)(int8_t)-haptic_scale((uint8_t)(-level > 127 ? 127 : -level), s_strength);
    return level <= 0 ? 0 : haptic_scale((uint8_t)(level > 127 ? 127 : level), s_strength);
}
// Every buzz, as it ends (this task): counted, and one that went wrong gets a line in battery.log, at most one a second
static void tally(const char *name, int done, int n, int want, int took, uint8_t ev, bool quiet)   // quiet: its own line said it
{
    static int64_t said_at = -1000000;
    int odd = haptic_buzz_odd(done, n, want, took, ev & DA_BROKEN_MASK);
    portENTER_CRITICAL(&s_tally_mux);
    if (!haptic_quick(name)) s_tally.named++;
    if (odd == 'c') s_tally.cut++;
    if (odd == 's') s_tally.slow++;
    if (odd == 'f') s_tally.fault++;
    if (name && !strcmp(name, "tap")) {
        if (!s_tally.tap_min || took < s_tally.tap_min) s_tally.tap_min = took;
        if (took > s_tally.tap_max) s_tally.tap_max = took;
    }
    portEXIT_CRITICAL(&s_tally_mux);
    int64_t now = esp_timer_get_time();
    if (!odd || quiet || now - said_at < 1000000) return;
    said_at = now;
    use_log("buzz %s: %.15s %d/%d, want %d ms took %d ms, str %d ev 0x%02x; I2C %d calls, %d failed (first %s on 0x%02x, SDA/SCL %d%d), %d ms in all, slowest %d ms; card read %s",
            odd == 'f' ? "fault" : odd == 'c' ? "cut short" : "slow", name ? name : "?", done, n, want, took, s_strength, ev,
            s_i2c_n, s_i2c_fail, s_i2c_fail ? esp_err_to_name(s_i2c_err) : "-", s_i2c_reg, s_i2c_lines >> 1 & 1, s_i2c_lines & 1, (int)(s_i2c_us / 1000), (int)(s_i2c_max_us / 1000), sprites_reading() ? "under way" : "none");
    char amp[20];   // the amplifier at the buzz's start
    if (s_amp_ms_ago < 0) strcpy(amp, "off");
    else snprintf(amp, sizeof amp, "on %d ms", s_amp_ms_ago);
    use_log("buzz why: amp %s; I2C fails %d nack %d timeout, last %s %d ms", amp, s_i2c_nack, s_i2c_tmo,
            s_i2c_last_kind == 't' ? "timeout" : s_i2c_last_kind == 'n' ? "nack" : "-", s_i2c_last_kind ? s_i2c_last_ms : 0);
}

static int64_t s_text_rest_until;   // a text tick that ran long: the ticks rest 2 s (they come back to back)
// The buzz is over. After a timeout: one stop write (inactive + standby: no drive, whatever OVERRIDE_VAL holds),
// not retried, no bus reset; the next buzz first puts back the period, config and smooth drive it left.
static bool buzz_guard_end(const char *name)
{
    if (!s_i2c_dead) return false;   // no timeout: the guard stays on to the buzz's end (s_guard = false there)
    s_guard = false;
    s_i2c_dead = false;
    s_left_dirty = true;
    int64_t t = esp_timer_get_time();
    esp_err_t e = i2c_master_transmit(s_dev, (const uint8_t[]){ DA_TOP_CTL1, DA_MODE_INACTIVE | DA_STANDBY_EN }, 2, 20);
    static int64_t said_at = -1000000;   // one line a second at most
    if (t - said_at >= 1000000) {
        said_at = t;
        use_log("buzz dropped: %.15s, I2C timeout on 0x%02x at %d ms; stop %s", name ? name : "?", s_dead_reg,
                (int)((t - s_guard_t0) / 1000), e == ESP_OK ? "ok" : "failed");
    }
    if (haptic_quick(name)) s_text_rest_until = t + 2000000;   // the ticks rest 2 s: the bus may still be stuck
    return true;
}
static void buzz_put_back(void)   // (after buzz_guard_on: a timeout here drops this buzz too)
{
    if (!s_left_dirty) return;
    s_left_dirty = false;
    if (s_smooth_on) smooth(false);
    wr(DA_TOP_CFG1, cfg_base());
    set_per(s_res_per);
}
static void play_seq(const hl_seq_t *q, const char *name)
{
    if (!q->n) return;
    bool text_tick = haptic_quick(name);   // every repeated tick (text, tap, detent, UI): they rest 2 s after one ran long
    if (text_tick && esp_timer_get_time() < s_text_rest_until) { haptic_skipped(); return; }
    buzz_guard_on();
    buzz_put_back();
    // Sharpness off resonance (datasheet 5.7.5): tracking, acceleration and rapid stop off, the
    // drive period set, and a brake is our reverse pulse again. At resonance the chip brakes.
    // With tracking switched off (Chip features) the chip can't rapid-stop either: same as wide.
    bool sm = s_chip & HAPTIC_CHIP_SMOOTH;
    // A crisp stop is always our own short reverse pulse now (owner, 17 Dec 11:31 AM: with Crisp stop
    // every custom buzz felt long whatever its length): the chip's rapid stop brakes on the motor's
    // back-EMF for as long as it judges, and since the motor was glued in that ran on; ours is 6 ms.
    bool wide = q->sharp != 0, track = (s_chip & HAPTIC_CHIP_TRACKING) && !sm, reverse = true;
    uint32_t hash = hl_seq_hash(q);
    int wm = wm_find(q);
    uint8_t base = cfg_base();
    uint8_t cfg = wide ? (base & ~(DA_CFG1_TRACKING | DA_CFG1_ACCEL)) : base;   // acceleration needs tracking
    if (sm) cfg = 0;   // custom wave: no tracking, BEMF, acceleration, rapid stop or PID (5.7.6)
    if ((cfg & DA_CFG1_ACCEL) && no_kick(hash)) cfg &= ~DA_CFG1_ACCEL;
    bool kick = cfg & DA_CFG1_ACCEL;
    wr(DA_TOP_CFG1, cfg);   // set while inactive (and picks up a Chip features change)
    if (sm) smooth(true);
    // Click's tick from the speaker (7:09 PM): the buzz waits the amplifier's wake-up so they land together
    bool tap = name && !strcmp(name, "tap");   // a control tap: Click's buzz, its sound half as loud
    if (tap && (s_chip & HAPTIC_CHIP_CLICK) && !audio_click_ready()) {
        audio_click_warm();   // a tap never waits for the speaker: this one buzzes alone, the next ones sound
    } else if (name && (tap || !strcmp(name, HL_CLICK)) && (s_chip & HAPTIC_CHIP_CLICK) && audio_click_at(tap))
        vTaskDelay(pdMS_TO_TICKS(audio_click_lead_ms()));
    int wide_per = wide ? hz_per(hl_sharp_hz(q->sharp, per_hz(s_res_per))) : 0;
    if (wide) set_per(wide_per);
    wr(DA_IRQ_EVENT1, 0xFF);   // start clean, so a fault seen after belongs to this pattern
    buzz_start_note();
    int64_t t0 = esp_timer_get_time();
    int done = q->n;   // steps played before a newer pattern cut in (the log line below)
    { int plan = 0; for (int i = 0; i < q->n; i++) plan += q->s[i].ms; wd_arm(wm >= 0 ? s_wm_ms[wm] + 4 : plan); }
    if (wm >= 0) {
        wr(DA_SEQ_CTL2, (uint8_t)wm);   // one pass of stored sequence wm
        wr(DA_TOP_CTL1, DA_MODE_RTWM | DA_STANDBY_EN);
        wr(DA_TOP_CTL1, DA_MODE_RTWM | DA_STANDBY_EN | DA_SEQ_START);
        for (int t = 0; t < s_wm_ms[wm] + 4; t += 10) {
            vTaskDelay(pdMS_TO_TICKS(10));
            if (uxQueueMessagesWaiting(s_q) || s_wd_fired || s_i2c_dead) break;
        }
        s_wm_plays++;
    } else {
        // datasheet 5.6.5.2: OVERRIDE_VAL first, then DRO mode (output starts ~0.75 ms later)
        wr(DA_TOP_CTL2, drive_val(q->s[0].level, reverse));
        wr(DA_TOP_CTL1, DA_MODE_DRO | DA_STANDBY_EN);
        bool idle = false;   // in standby after a brake, until the next pulse
        for (int i = 0; i < q->n; i++) {
            if (s_i2c_dead) { done = i; break; }   // a timeout: the rest isn't played
            // Off resonance the brake goes back to the motor's own period, so it lands against the swing
            // (owner, 17 Dec 11:35 AM: 184 Hz, 12 ms, crisp, still long).
            if (i && q->s[i].level < 0 && !sm) {
                // The crisp stop: half a motor cycle of reverse drive, against the swing, from the saved
                // resonance (owner, 17 Dec 11:50 AM: the 6 ms one was a whole 158 Hz cycle, so it ended in
                // step and set the motor going again). Stays in DRO; acceleration off for it, since with
                // kick start the chip reads the drive unsigned and -100 was a forward push.
                if (wide) set_per(s_res_per);
                wr(DA_TOP_CFG1, base & ~DA_CFG1_ACCEL);
                wr(DA_TOP_CTL2, drive_val(q->s[i].level, true));
                esp_rom_delay_us(brake_us());
                drive_off();
                if (wide) set_per(wide_per);
                wr(DA_TOP_CFG1, cfg);
                // A pause after the brake stays in standby, and the next pulse starts from there like
                // the first did, kick and all (owner, 20 Dec 12:24 PM: Start and Silent on, two pulses
                // each, felt like one: the second began mid-DRO from a drive of 0, so the chip gave it
                // no kick start, and Start's 4 ms pulse is nothing without one)
                if (i + 1 < q->n && q->s[i + 1].level != 0) {
                    wr(DA_TOP_CTL2, drive_val(q->s[i + 1].level, reverse));
                    wr(DA_TOP_CTL1, DA_MODE_DRO | DA_STANDBY_EN);
                } else idle = true;
                continue;
            } else if (idle && q->s[i].level > 0) {   // a pulse after a braked pause: a fresh start
                wr(DA_TOP_CTL2, drive_val(q->s[i].level, reverse));
                wr(DA_TOP_CTL1, DA_MODE_DRO | DA_STANDBY_EN);
                idle = false;
            } else if (idle) {   // still the pause: standby, nothing to write
            } else if (i && q->s[i - 1].level < 0 && !sm) {   // after the brake: DRO already set again
            } else if (i) wr(DA_TOP_CTL2, drive_val(q->s[i].level, reverse));
            if (q->s[i].level > 0 && q->s[i].ms >= 20) {   // VDD mid-buzz: the chip only samples while driving
                vTaskDelay(pdMS_TO_TICKS(q->s[i].ms / 2));
                int v = da_vdd_mv(rd(DA_ADC_VDD_H), rd(DA_ADC_VDD_L));
                if (v > 0) s_vdd_mv = v;
                vTaskDelay(pdMS_TO_TICKS(q->s[i].ms - q->s[i].ms / 2));
            } else {
                vTaskDelay(pdMS_TO_TICKS(q->s[i].ms));
            }
            if (uxQueueMessagesWaiting(s_q)) { done = i + 1; break; }   // a newer pattern cuts this one short
            if (s_wd_fired) { done = i + 1; break; }                    // ran past its plan: the watchdog stopped it
        }
    }
    int want = 0;
    for (int i = 0; i < q->n; i++) want += q->s[i].ms;
    { int v = da_vdd_mv(rd(DA_ADC_VDD_H), rd(DA_ADC_VDD_L)); if (v > 0) s_vdd_mv = v; }   // keeps the last real one
    int fails = s_i2c_fail;
    drive_off();
    if (buzz_guard_end(name)) {   // an I2C timeout, playing or stopping: one stop write, the rest skipped (no bus reset)
        wd_disarm();
        tally(name, done, q->n, want, (int)((esp_timer_get_time() - t0) / 1000), 0, true);
        return;
    }
    if (s_i2c_fail > fails && s_bus) {   // the stop didn't get through (a NACK): free the bus (SCL clocked) and stop again
        esp_err_t r = i2c_master_bus_reset(s_bus);
        drive_off();
        use_log("haptic I2C: the stop failed; bus reset %s, stop again %s", esp_err_to_name(r),
                s_i2c_fail > fails + 2 ? "failed too" : "ok");
    }
    wd_disarm();
    if (s_wd_fired) use_log("buzz held: %.15s stopped by the watchdog at %d ms (this task back at %d ms, %d I2C retries, card read %s)",
                            name ? name : "?", s_wd_at_ms, (int)((esp_timer_get_time() - t0) / 1000), s_wd_tries,
                            s_wd_card ? "under way" : "none");
    if (sm) smooth(false);
    wr(DA_TOP_CFG1, base);   // at rest the config is always the plain one (a brake may have left acceleration off)
    if (wide) set_per(s_res_per);
    else if (track && !s_res_saved) res_measure(false);   // static once saved (owner, 17 Dec 11:39 AM: assembled, no recalibrating); Resonance card's remeasure still can
    uint8_t ev = rd(DA_IRQ_EVENT1);
    if (wm >= 0 && (ev & DA_E_SEQ_FAULT)) {
        s_wm_n = -1;   // the memory isn't right: everything plays step by step from now on
        ESP_LOGW(TAG, "%s from waveform memory faulted (0x%02x): memory off", name, ev);
    }
    s_played++;
    if (kick && (ev & DA_E_WARNING)) {   // held at the rated ceiling: not a fault, but this one goes kick-less
        s_limited++;
        // nothing learned (owner, 17 Dec 11:47 AM: the same tap felt different the second time): the
        // pattern keeps its kick every play, so each play starts from the same chip state
        ESP_LOGI(TAG, "%s: kick start held at ABSMAX (0x%02x)", name, ev);
        ev &= ~DA_E_WARNING;
        wr(DA_IRQ_EVENT1, DA_E_WARNING);
    }
    if (ev & DA_FAULT_MASK) {
        s_faults++;
        ESP_LOGW(TAG, "%s ended with fault bits 0x%02x", name, ev);
        wr(DA_IRQ_EVENT1, 0xFF);
    }
    // One line per buzz in events.log (owner, 17 Dec 11:53 AM: the same row felt short, long, then
    // high-pitched): what was asked, what the chip was set to, how long it really took, what cut it
    // A slider's 1 % clicks and the tap Click: serial only. Dozens a second into events.log on the SD
    // card overflowed this task's stack at 1:03 PM (Volume feel drag) and left the motor not answering
    bool dropped = buzz_guard_end(name);   // a timeout while putting things back: stopped again, said once
    s_guard = false;
    tally(name, done, q->n, want, (int)((esp_timer_get_time() - t0) / 1000), ev, dropped);
    if (text_tick && (esp_timer_get_time() - t0) / 1000 > want + HAPTIC_WD_SLACK_MS)
        s_text_rest_until = esp_timer_get_time() + 2000000;
    if (haptic_quick(name)) s_quick++;
    (haptic_quick(name) ? haptic_log_serial : storage_event)("haptic: %s steps %d/%d want %d ms took %d ms cfg 0x%02x sharp %d kick %d wm %d res %d Hz str %d ev 0x%02x",
                  name ? name : "?", done, q->n, want, (int)((esp_timer_get_time() - t0) / 1000), cfg, q->sharp,
                  kick, wm, per_hz(s_res_per), s_strength, ev);
}

// ---- haptics phase 2: the event player (haptic_event.h). Segments from hx_render, streamed in DRO.
// Near resonance (the frozen 158 Hz) a drive runs with frequency tracking, and with the kick start where the
// segment asks; further out tracking and kick are off and the drive period is set from the sharpness.
// The config only changes while the chip is inactive, so a change is: off, set, DRO again (~0.4 ms).
// Brakes: half a cycle of reverse drive at resonance (today's crisp stop), or with HAPTIC_CHIP_CL_BRAKE
// the chip's own sensed stop: tracking and RAPID_STOP on, the drive dropped, and the chip brakes on the
// motor's back-EMF until it judges it still (waited out, at most HX_CL_WAIT_MS).
#define HX_CL_WAIT_MS 15
static void hx_wait_us(int us)
{
    if (us >= 10000) { vTaskDelay(pdMS_TO_TICKS(us / 1000)); us %= 1000; }
    if (us > 0) esp_rom_delay_us(us);
}
static int s_hx_brakes, s_hx_cl;   // for the log line: brakes played, of them closed-loop
static void play_events(const hx_pattern_t *p)
{
    EXT_RAM_BSS_ATTR static hx_seg_t seg[HX_SEG_MAX];   // the haptic task only (PSRAM)
    int res_hz = per_hz(s_res_per);
    int n = hx_render(p, res_hz, seg, HX_SEG_MAX);
    if (n <= 0) { ESP_LOGW(TAG, "%s not played: %s", p->name, hx_check(p) ? hx_check(p) : "too many segments"); return; }
    if (haptic_quick(p->name) && esp_timer_get_time() < s_text_rest_until) { haptic_skipped(); return; }
    buzz_guard_on();
    buzz_put_back();
    uint8_t base = cfg_base();
    bool cl = s_chip & HAPTIC_CHIP_CL_BRAKE;
    bool tap = !strcmp(p->name, "tap");   // the every-tap click: like the old tap, it never waits for the speaker
    if (p->sound != HX_SOUND_NONE && (s_chip & HAPTIC_CHIP_CLICK)) {
        if (tap && !audio_click_ready()) audio_click_warm();   // this one buzzes alone, the next ones sound
        else if (audio_click_at(tap || p->sound == HX_SOUND_SOFT))
            vTaskDelay(pdMS_TO_TICKS(audio_click_lead_ms()));   // sound and buzz land together
    }
    wr(DA_IRQ_EVENT1, 0xFF);
    buzz_start_note();   // (named buzzes kept the last stepped buzz's I2C counts until 26 Dec)
    int64_t t0 = esp_timer_get_time();
    int cur_cfg = -1, cur_per = s_res_per, done = n, brakes = 0, cls = 0;
    bool on = false;
    for (int k = 0; k < n; k++) {
        if (s_i2c_dead) { done = k; break; }   // a timeout: the rest isn't played
        const hx_seg_t *g = &seg[k];
        if (g->flags & HX_SEG_BRAKE) {
            brakes++;
            if (cur_per != s_res_per) { set_per(s_res_per); cur_per = s_res_per; }
            if (cl) {   // the chip stops it, sensing the motor
                cls++;
                uint8_t c = (base | DA_CFG1_TRACKING) & ~DA_CFG1_ACCEL;   // FREQ_TRACK + RAPID_STOP
                drive_off();
                wr(DA_TOP_CFG1, c);
                wr(DA_TOP_CTL2, 0);
                wr(DA_TOP_CTL1, DA_MODE_DRO | DA_STANDBY_EN);
                esp_rom_delay_us(500);
                drive_off();   // leaving DRO with RAPID_STOP on: the chip's brake
                vTaskDelay(pdMS_TO_TICKS(HX_CL_WAIT_MS));
                cur_cfg = c;
                on = false;
            } else {    // half a cycle of reverse drive, against the swing (signed: acceleration off)
                uint8_t c = base & ~DA_CFG1_ACCEL;
                if (cur_cfg != c) { if (on) drive_off(); wr(DA_TOP_CFG1, c); cur_cfg = c; on = false; }
                wr(DA_TOP_CTL2, drive_val(g->level, true));
                if (!on) wr(DA_TOP_CTL1, DA_MODE_DRO | DA_STANDBY_EN);
                hx_wait_us(g->us);
                drive_off();
                on = false;
            }
        } else if (g->level <= 0) {   // a pause
            if (on) { drive_off(); on = false; }
            hx_wait_us(g->us);
        } else {
            int d = g->hz - res_hz;
            bool near = (d < 0 ? -d : d) * 100 <= res_hz * 2;   // within 2 %: at resonance, tracked
            uint8_t c = near ? ((g->flags & HX_SEG_KICK) ? base : (base & ~DA_CFG1_ACCEL))
                             : (base & ~(DA_CFG1_TRACKING | DA_CFG1_ACCEL));
            int per = near ? s_res_per : hz_per(g->hz);
            if (c != cur_cfg || per != cur_per) {
                if (on) { drive_off(); on = false; }
                if (c != cur_cfg) { wr(DA_TOP_CFG1, c); cur_cfg = c; }
                if (per != cur_per) { set_per(per); cur_per = per; }
            }
            // with acceleration on OVERRIDE_VAL is unsigned, off it's signed: positive either way
            wr(DA_TOP_CTL2, drive_val(g->level, false));
            if (!on) { wr(DA_TOP_CTL1, DA_MODE_DRO | DA_STANDBY_EN); on = true; }
            hx_wait_us(g->us);
        }
        if (uxQueueMessagesWaiting(s_q)) { done = k + 1; break; }   // a newer pattern cuts this one short
    }
    drive_off();
    if (buzz_guard_end(p->name)) {   // an I2C timeout: one stop write, the rest skipped
        tally(p->name, done, n, hx_render_us(seg, n) / 1000, (int)((esp_timer_get_time() - t0) / 1000), 0, true);
        return;
    }
    wr(DA_TOP_CFG1, base);
    if (cur_per != s_res_per) set_per(s_res_per);
    uint8_t ev = rd(DA_IRQ_EVENT1);
    if (ev) wr(DA_IRQ_EVENT1, 0xFF);
    bool dropped = buzz_guard_end(p->name);   // a timeout while putting things back: stopped again, said once
    s_guard = false;
    if (ev & DA_BROKEN_MASK) s_faults++;
    s_played++;
    s_hx_brakes += brakes;
    s_hx_cl += cls;
    // (a closed-loop brake waits for the motor, up to HX_CL_WAIT_MS each: not slow)
    tally(p->name, done, n, hx_render_us(seg, n) / 1000 + cls * HX_CL_WAIT_MS, (int)((esp_timer_get_time() - t0) / 1000), ev, dropped);
    if (haptic_quick(p->name)) s_quick++;   // (this player had no such exception: every tap wrote to the SD card)
    (haptic_quick(p->name) ? haptic_log_serial : storage_event)("haptic: %s (named) segs %d/%d want %d ms took %d ms brakes %d closed-loop %d res %d Hz str %d ev 0x%02x",
                  p->name, done, n, hx_render_us(seg, n) / 1000, (int)((esp_timer_get_time() - t0) / 1000),
                  brakes, cls, res_hz, s_strength, ev);
}

static void play(const haptic_pattern_t *p)
{
    hl_seq_t q = { .n = p->n };
    for (int i = 0; i < p->n; i++) q.s[i] = (hl_step_t){ p->steps[i].level, p->steps[i].ms };
    play_seq(&q, p->name);
}

// ---- the Haptics lab: one slot for a step list it hands over, and a saved tune per preset
// A few slots, one per queued step list: with one, a tap's Click queued right behind a Haptics row
// overwrote the row's pattern before the task read it (8:24 PM). The queue holds 4 and the task copies
// one out before playing, so 6 slots never wrap onto a live one.
#define LAB_SLOTS 6
#define LAB_SLOT(k) (-10 - (k))
#define IS_LAB(id)  ((id) <= -10 && (id) > -10 - LAB_SLOTS)
EXT_RAM_BSS_ATTR static hl_seq_t s_lab[LAB_SLOTS];   // PSRAM (19 Dec: internal RAM)
static char s_lab_name[LAB_SLOTS][24];
static int s_lab_next;
static portMUX_TYPE s_lab_mux = portMUX_INITIALIZER_UNLOCKED;
static hl_tune_t s_tune[32];

// Saved tunes are one per preset, in preset order. "hl_tune3" since the 7:25 PM cleanup; the older
// blobs used this order, so a tune is carried to its preset by name, and those of deleted presets
// (and Click's and Start's, which are new patterns now) are dropped.
static const char *const OLD_ORDER[] = { "Silent on", NULL /* Click */, NULL /* Tap */, NULL /* Double tap */,
    "Success", NULL /* Failure */, NULL /* Retry */, NULL /* Start */, "Stop", NULL /* Up */, NULL /* Down */,
    "Error" /* was Notification */, "Heartbeat", "Purr on", "Long" };
// "hl_tune3" (16 Dec 7:25 PM - 17 Dec 1:04 PM) was in this order, with the three Music presets in it
static const char *const ORDER3[] = { "Silent on", "UI (every tap)", "Success", "Start", "Stop", NULL /* Music up */,
    NULL /* Music down */, "Error", "Heartbeat", "Purr on", "Long", "Silent, three", NULL /* Music up, fast */, "Purr off", "Purr, quick" };
// "hl_tune4" (17 Dec 1:04 PM - 18 Dec) was in this order, with Long and Silent, three in it
static const char *const ORDER4[] = { "Silent on", "UI (every tap)", "Success", "Start", "Stop", "Error", "Heartbeat",
    "Purr on", NULL /* Long */, NULL /* Silent, three */, "Purr off", "Purr, quick" };
static void tune_from(const char *const *order, int n, int old, hl_tune_t t)
{
    int i = old < n && order[old] ? hl_preset_find(order[old]) : -1;
    if (i >= 0 && i < 32) s_tune[i] = hl_tune_clamp(t);
}
static void tune_from_old(int old, hl_tune_t t)
{
    int i = old < (int)(sizeof(OLD_ORDER) / sizeof(OLD_ORDER[0])) ? hl_preset_find(OLD_ORDER[old]) : -1;
    if (i >= 0 && i < 32) s_tune[i] = hl_tune_clamp(t);
}
static void tunes_load(void)
{
    int n = hl_preset_count();
    for (int i = 0; i < n && i < 32; i++) s_tune[i] = hl_tune_default(hl_preset(i));
    nvs_handle_t h;
    if (nvs_open("puffs", NVS_READONLY, &h) != ESP_OK) return;
    hl_tune_t t[32];
    size_t sz = sizeof(t);
    if (nvs_get_blob(h, "hl_tune5", t, &sz) == ESP_OK) {
        for (size_t i = 0; i < sz / sizeof(hl_tune_t) && i < (size_t)n; i++) s_tune[i] = hl_tune_clamp(t[i]);
    } else if (sz = sizeof(t), nvs_get_blob(h, "hl_tune4", t, &sz) == ESP_OK) {
        for (size_t i = 0; i < sz / sizeof(hl_tune_t); i++) tune_from(ORDER4, (int)(sizeof(ORDER4) / sizeof(ORDER4[0])), (int)i, t[i]);
    } else if (sz = sizeof(t), nvs_get_blob(h, "hl_tune3", t, &sz) == ESP_OK) {
        for (size_t i = 0; i < sz / sizeof(hl_tune_t); i++) tune_from(ORDER3, (int)(sizeof(ORDER3) / sizeof(ORDER3[0])), (int)i, t[i]);
    } else if (sz = sizeof(t), nvs_get_blob(h, "hl_tune2", t, &sz) == ESP_OK) {
        for (size_t i = 0; i < sz / sizeof(hl_tune_t); i++) tune_from_old((int)i, t[i]);
    } else {   // before Sharpness: 3 bytes a tune in "hl_tune"; those play at resonance
        uint8_t o[32 * 3];
        sz = sizeof(o);
        if (nvs_get_blob(h, "hl_tune", o, &sz) == ESP_OK)
            for (size_t i = 0; i < sz / 3; i++)
                tune_from_old((int)i, (hl_tune_t){ o[3 * i], o[3 * i + 1], o[3 * i + 2], HL_SHARP_MID });
    }
    nvs_close(h);
}

hl_tune_t haptic_lab_tune(int preset)
{
    const hl_preset_t *p = hl_preset(preset);
    return p ? s_tune[preset] : (hl_tune_t){ 100, 100, 0, HL_SHARP_MID };
}

void haptic_lab_set_tune(int preset, const hl_tune_t *t)
{
    const hl_preset_t *p = hl_preset(preset);
    if (!p) return;
    s_tune[preset] = t ? hl_tune_clamp(*t) : hl_tune_default(p);   // NULL: Reset
    nvs_handle_t h;
    if (nvs_open("puffs", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "hl_tune5", s_tune, hl_preset_count() * sizeof(hl_tune_t));
    nvs_commit(h);
    nvs_close(h);
}

void haptic_lab_seq(int preset, hl_seq_t *out)
{
    const hl_preset_t *p = hl_preset(preset);
    if (!p) { out->n = 0; return; }
    hl_tune_apply(p, &s_tune[preset], out);
}

void haptic_play_seq(const hl_seq_t *q, const char *name)
{
    if (!haptic_present() || hl_check(q)) {
        if (q && hl_check(q)) ESP_LOGW(TAG, "%s not played: %s", name ? name : "?", hl_check(q));
        return;
    }
    portENTER_CRITICAL(&s_lab_mux);
    int k = s_lab_next;
    s_lab_next = (k + 1) % LAB_SLOTS;
    s_lab[k] = *q;
    strlcpy(s_lab_name[k], name ? name : "lab", sizeof(s_lab_name[k]));
    portEXIT_CRITICAL(&s_lab_mux);
    int v = LAB_SLOT(k);
    if (xQueueSend(s_q, &v, 0) != pdTRUE) { TALLY(dropped); ESP_LOGW(TAG, "queue full, lab dropped"); }
}

// Phase 2 patterns queue as copies, like the lab's step lists: ids -40 - k
#define HX_SLOTS 6
#define HX_ID(k)    (-40 - (k))
#define IS_HX(id)   ((id) <= -40 && (id) > -40 - HX_SLOTS)
static hx_pattern_t s_hx_p[HX_SLOTS];
EXT_RAM_BSS_ATTR static hx_event_t s_hx_ev[HX_SLOTS][HX_EV_MAX];   // PSRAM
static char s_hx_name[HX_SLOTS][24];
static int s_hx_next;
bool haptic_play_events(const hx_pattern_t *p)
{
    if (!p || p->n < 1 || p->n > HX_EV_MAX || hx_check(p) || !haptic_present()) return false;
    portENTER_CRITICAL(&s_lab_mux);
    int k = s_hx_next;
    s_hx_next = (k + 1) % HX_SLOTS;
    memcpy(s_hx_ev[k], p->ev, p->n * sizeof(hx_event_t));
    strlcpy(s_hx_name[k], p->name ? p->name : "event", sizeof(s_hx_name[k]));
    s_hx_p[k] = (hx_pattern_t){ s_hx_name[k], p->sound, p->n, s_hx_ev[k] };
    portEXIT_CRITICAL(&s_lab_mux);
    int v = HX_ID(k);
    if (xQueueSend(s_q, &v, 0) == pdTRUE) return true;
    TALLY(dropped);
    return false;
}
// The editor's saved edits: per named haptic, an intensity and sharpness per event ("hx_ed1")
static hx_edit_t s_hx_ed[16][HX_EV_MAX];
static bool s_hx_ed_loaded;
static void hx_ed_load(void)
{
    if (s_hx_ed_loaded) return;
    s_hx_ed_loaded = true;
    memset(s_hx_ed, 0xFF, sizeof(s_hx_ed));
    nvs_handle_t h;
    size_t sz = sizeof(s_hx_ed);
    if (nvs_open("puffs", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, "hx_ed1", s_hx_ed, &sz) != ESP_OK) memset(s_hx_ed, 0xFF, sizeof(s_hx_ed));
        nvs_close(h);
    }
}
void haptic_hx_edits(int named, hx_edit_t out[HX_EV_MAX])
{
    hx_ed_load();
    if (named >= 0 && named < 16) memcpy(out, s_hx_ed[named], sizeof(s_hx_ed[0]));
    else memset(out, 0xFF, sizeof(s_hx_ed[0]));
}
void haptic_hx_save(int named, const hx_edit_t ed[HX_EV_MAX])
{
    hx_ed_load();
    if (named < 0 || named >= 16) return;
    if (ed) memcpy(s_hx_ed[named], ed, sizeof(s_hx_ed[0]));
    else memset(s_hx_ed[named], 0xFF, sizeof(s_hx_ed[0]));
    nvs_handle_t h;
    if (nvs_open("puffs", NVS_READWRITE, &h) == ESP_OK) { nvs_set_blob(h, "hx_ed1", s_hx_ed, sizeof(s_hx_ed)); nvs_commit(h); nvs_close(h); }
}
bool haptic_click(const char *as, bool sound)
{
    // A control tap ("tap") plays Experimental's named "Warning" with any edits saved for it in the editor
    // (owner, 20 Dec 3:29 PM), always (7:01 PM: no switch any more). Its click sound is Selection's (the name
    // "tap" gives the half-loud click, at Click volume; 0 % = none). Detents, ticks and text ticks stay
    // Selection. ui_micro's tap gate drops a tap while a buzz plays or waits.
    int sel = hx_named_index("selection");
    if (sel < 0) return false;
    int i = haptic_click_is_buzz(as) ? hx_named_index("warning") : sel;
    if (i < 0) i = sel;
    const hx_pattern_t *d = hx_named(i);
    hx_edit_t ed[HX_EV_MAX];
    hx_event_t ev[HX_EV_MAX];
    haptic_hx_edits(i, ed);
    hx_pattern_t p = { as, sound ? hx_named(sel)->sound : HX_SOUND_NONE, (uint8_t)hx_apply(d, ed, ev), ev };
    return haptic_play_events(&p);
}
bool haptic_play_named(const char *name)
{
    int i = hx_named_index(name);
    if (i < 0) return false;
    const hx_pattern_t *d = hx_named(i);
    hx_edit_t ed[HX_EV_MAX];
    hx_event_t ev[HX_EV_MAX];
    haptic_hx_edits(i, ed);
    hx_pattern_t p = { d->name, d->sound, (uint8_t)hx_apply(d, ed, ev), ev };
    return haptic_play_events(&p);
}

bool haptic_busy(void) { return haptic_present() && (s_busy || uxQueueMessagesWaiting(s_q)); }

static void haptic_task(void *arg)
{
    (void)arg;
    for (;;) {
        int id;
        if (xQueueReceive(s_q, &id, portMAX_DELAY) != pdTRUE) continue;
        s_busy = true;
        // A screen pass is silent. Its strokes land as taps (camera alert rows): each gave a
        // buzz and a click, and the click turned the speaker's amplifier on. Nothing plays while one runs.
        if (s_strength > 0 && (!screen_pass_running() || id == REMEASURE_SLOT)) {
            if (id == REMEASURE_SLOT) {   // 150 ms at resonance with tracking on, whatever the switch says
                hl_seq_t q = { .n = 1, .s = { { 90, 150 } } };
                int was = s_chip;
                s_chip |= HAPTIC_CHIP_TRACKING;
                s_chip &= ~HAPTIC_CHIP_MEMORY;
                wr(DA_TOP_CFG1, cfg_base());
                play_seq(&q, "remeasure");
                res_measure(true);
                s_chip = was;
                wr(DA_TOP_CFG1, cfg_base());
            } else if (IS_HX(id)) {
                hx_pattern_t p;
                hx_event_t ev[HX_EV_MAX];
                int k = -40 - id;
                portENTER_CRITICAL(&s_lab_mux);
                p = s_hx_p[k];
                memcpy(ev, s_hx_ev[k], sizeof(ev));
                portEXIT_CRITICAL(&s_lab_mux);
                p.ev = ev;
                play_events(&p);
            } else if (IS_LAB(id)) {
                hl_seq_t q;
                char name[24];
                int k = -10 - id;
                portENTER_CRITICAL(&s_lab_mux);
                q = s_lab[k];
                memcpy(name, s_lab_name[k], sizeof(name));
                portEXIT_CRITICAL(&s_lab_mux);
                play_seq(&q, name);
            } else if (id == HAPTIC_SILENT_ON) {
                hl_seq_t q;   // the Silent switch as tuned in the Haptics app (its default is the pattern, braked)
                haptic_lab_seq(HL_SILENT, &q);
                if (hl_check(&q)) play(haptic_pattern(id));
                else play_seq(&q, "silent_on");
            } else {
                const haptic_pattern_t *p = haptic_pattern(id);
                if (p) play(p);
            }
        }
        s_busy = false;
    }
}

static esp_err_t haptic_start_here(void)
{
    nvs_handle_t n;
    uint8_t st = 100;
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "haptic", &st); nvs_close(n); }
    s_strength = st > 100 ? 100 : st;
    tunes_load();

    haptic_pins_t c[8];
    size_t nc = haptic_pin_candidates(c, 8);
    int tries = 0;
    for (; tries < HAPTIC_PROBE_TRIES && !s_bus; tries++) {   // up to 3 tries, a bus recovery between
        if (tries) {
            bus_recover(c[0].sda, c[0].scl);
            bus_general_reset(c[0].sda, c[0].scl);
            bus_general_reset(c[0].scl, c[0].sda);   // the wires may be the other way round
            vTaskDelay(pdMS_TO_TICKS(HAPTIC_PROBE_GAP_MS));
        }
        for (size_t i = 0; i < nc && !s_bus; i++)
            if (try_pins(c[i].sda, c[i].scl)) { s_sda = c[i].sda; s_scl = c[i].scl; }
    }
    if (s_bus && tries > 1) storage_event("haptic: DA7280 answered on try %d (bus recovered)", tries);
    if (!s_bus) {
        // the lines at rest, pulled up (12:04 PM: probe timeouts): both 1 = nothing answers (a loose wire or
        // an unpowered board's pins float high on the pull-ups); 0 = held low (a stuck chip, or an unpowered one
        // clamping them through its protection diodes)
        gpio_config_t g = { .pin_bit_mask = (1ULL << c[0].sda) | (1ULL << c[0].scl), .mode = GPIO_MODE_INPUT,
                            .pull_up_en = GPIO_PULLUP_ENABLE };
        gpio_config(&g);
        esp_rom_delay_us(50);
        int sda = gpio_get_level(c[0].sda), scl = gpio_get_level(c[0].scl);
        gpio_reset_pin(c[0].sda);
        gpio_reset_pin(c[0].scl);
        storage_event("haptic: DA7280 not found after %d tries (SDA%d %d, SCL%d %d)", tries, c[0].sda, sda, c[0].scl, scl);
        ESP_LOGI(TAG, "no haptic driver on the header (0x%02x): buzzes are off", DA7280_ADDR);
        return ESP_ERR_NOT_FOUND;
    }
    i2c_device_config_t dc = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DA7280_ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_bus, &dc, &s_dev), TAG, "add device");
    uint8_t rev = rd(DA_CHIP_REV);
    if (rev != DA7280_CHIP_REV) ESP_LOGW(TAG, "CHIP_REV 0x%02x (expected 0x%02x)", rev, DA7280_CHIP_REV);

    haptic_reg_t regs[16];
    size_t nr = haptic_config_regs(&HAPTIC_G1040003D, regs, 16);
    for (size_t i = 0; i < nr; i++) ESP_RETURN_ON_ERROR(wr(regs[i].reg, regs[i].val), TAG, "config 0x%02x", regs[i].reg);
    uint8_t chip = HAPTIC_CHIP_DEFAULT;
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "hl_chip2", &chip); nvs_close(n); }
    s_chip = chip & HAPTIC_CHIP_ALL;
    wr(DA_TOP_CFG1, cfg_base());
    s_seq_ctl1 = rd(DA_SEQ_CTL1) & ~0x02;
    s_cfg4 = rd(DA_TOP_CFG4) & ~0x80;
    s_ph_h = rd(DA_FRQ_PHASE_H);
    s_ph_l = rd(DA_FRQ_PHASE_L) & ~0x80;
    wr(DA_TOP_CTL1, DA_MODE_INACTIVE | DA_STANDBY_EN);
    // closed-case calibration (owner, 17 Dec 11:39 AM: assembled, static): 158 Hz measured in the case, used
    // whenever nothing is saved, so no buzz ever measures by itself; the Resonance card's remeasure still can
    s_res_per = HAPTIC_CASE_PER;
    s_res_saved = true;
    uint16_t saved = 0;
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u16(n, "lra_per2", &saved); nvs_close(n); }
    int shz = per_hz(saved);
    if (shz >= RES_LO_HZ && shz <= RES_HI_HZ) { s_res_per = saved; set_per(saved); s_res_saved = true; }
    ESP_LOGI(TAG, "resonance %d Hz (%s)", per_hz(s_res_per), s_res_per == saved ? "measured" : "closed-case default");
    if (s_chip & HAPTIC_CHIP_MEMORY) wm_load();   // off by default: no memory write at boot

    esp_register_shutdown_handler(haptic_shutdown);
    s_q = xQueueCreate(4, sizeof(int));
    // Core 1, above everything there but the mic: on core 0 at 4 it sat under the screen's drawing (6), so a tap that
    // opened something heavy buzzed late and stretched (owner, 20 Dec 7:16 PM, the drawer's Messages tile)
    xTaskCreatePinnedToCore(haptic_task, "haptic", 10240, NULL, 11, NULL, 1);   // 11: over the mics (10) too. In a call their echo canceller works 20 ms at a time, and a 9 ms tick took 31 (21 Dec). It sleeps through a buzz, a brake's few ms apart, which the mics' own buffers cover. 10 KB (1:03 PM: 7 KB overflowed too): a lab step list (256 B) and the per-buzz log line, which opens events.log on the SD card
    ESP_LOGI(TAG, "DA7280 found: SDA GPIO%d, SCL GPIO%d, rev 0x%02x, strength %d %%", s_sda, s_scl, rev, s_strength);
    return ESP_OK;
}

// The bus is made on core 1, the haptic task's own (26 Dec): an I2C interrupt goes to the core that allocated it,
// and app_main runs on core 0. With the interrupt there and the task on core 1, anything that held core 0's
// interrupts off (a critical section, a long ISR) let the task's 20 ms wait run out on core 1 before the
// finished transfer's interrupt was served: ESP_ERR_INVALID_STATE with the lines high, then the driver's resets.
// On the task's own core, a task that can run has had its interrupt served first. The one-shot task's stack is
// internal (it reads NVS, which can't run on a PSRAM stack): 6 KB for the probe, given back when it ends.
typedef struct { volatile bool done; esp_err_t r; } haptic_boot_t;
static void haptic_boot_task(void *arg)
{
    haptic_boot_t *b = arg;
    b->r = haptic_start_here();
    b->done = true;   // the last touch of *b (the caller's stack): the caller goes on from here
    vTaskDelete(NULL);
}
esp_err_t haptic_start(void)
{
    if (xPortGetCoreID() == 1) return haptic_start_here();
    haptic_boot_t b = { .done = false, .r = ESP_FAIL };
    if (xTaskCreatePinnedToCore(haptic_boot_task, "haptic_boot", 6144, &b, 5, NULL, 1) != pdPASS)
        return haptic_start_here();   // no room for it: as before, from here
    while (!b.done) vTaskDelay(pdMS_TO_TICKS(2));
    return b.r;
}

bool haptic_present(void) { return s_dev && s_q; }
// Not found at boot: another look when a buzz is wanted, at most every 3 s (17 Dec 12:02 PM)
bool haptic_ensure(void)
{
    static int64_t tried_at;   // not found: another look on a wanted buzz, at most every 3 s (12:02 PM)
    if (haptic_present()) return true;
    int64_t now = esp_timer_get_time();
    if (s_bus || (tried_at && now - tried_at < 3000000)) return false;
    tried_at = now;
    ESP_LOGI(TAG, "looking for the haptic driver again");
    return haptic_start() == ESP_OK && haptic_present();
}
bool haptic_resonance_measured(void) { return s_res_saved; }
int haptic_chip(void) { return s_chip; }
void haptic_set_chip(int f)
{
    s_chip = f & HAPTIC_CHIP_ALL;   // the task reads it at the next buzz; at rest the register follows there too
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) { nvs_set_u8(n, "hl_chip2", (uint8_t)s_chip); nvs_commit(n); nvs_close(n); }
}
void haptic_remeasure(void)
{
    int v = REMEASURE_SLOT;
    if (haptic_present()) xQueueSend(s_q, &v, 0);
}
int haptic_resonance_hz(void) { return s_res_per ? per_hz(s_res_per) : (int)HAPTIC_G1040003D.freq_hz; }

void haptic_play(haptic_id_t id)
{
    if (!haptic_present() || !haptic_pattern((int)id)) return;
    int v = (int)id;
    if (xQueueSend(s_q, &v, 0) != pdTRUE) { TALLY(dropped); ESP_LOGW(TAG, "queue full, %d dropped", v); }
}

void haptic_stop(void)
{
    if (!haptic_present()) return;
    xQueueReset(s_q);
    drive_off();
}

void haptic_set_strength(int pct)
{
    s_strength = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) { nvs_set_u8(n, "haptic", (uint8_t)s_strength); nvs_commit(n); nvs_close(n); }
}
int haptic_strength(void) { return s_strength; }

void haptic_info(haptic_info_t *o)
{
    memset(o, 0, sizeof(*o));
    o->present = haptic_present();
    o->sda = s_sda;
    o->scl = s_scl;
    o->played = s_played;
    o->faults = s_faults;
    o->res_per = s_res_per;
    o->res_meas = s_res_meas;
    o->wm_stored = s_wm_n;
    o->wm_plays = s_wm_plays;
    o->chip = s_chip;
    o->limited = s_limited;
    o->no_kick = s_no_kick_n;
    if (!o->present) return;
    o->chip_rev = rd(DA_CHIP_REV);
    o->irq_event1 = rd(DA_IRQ_EVENT1);
    o->top_cfg1 = rd(DA_TOP_CFG1);
    o->actuator1 = rd(DA_ACTUATOR1);
    o->actuator2 = rd(DA_ACTUATOR2);
    o->actuator3 = rd(DA_ACTUATOR3) & 0x1F;
    o->v2i_h = rd(DA_V2I_H);
    o->v2i_l = rd(DA_V2I_L);
    o->per_h = rd(DA_LRA_PER_H);
    o->per_l = rd(DA_LRA_PER_L) & 0x7F;
    o->vdd_mv = s_vdd_mv;   // read mid-buzz; -1 until a real reading
    o->imp_mohm = da_imp_mohm(rd(DA_CALIB_IMP_H), rd(DA_CALIB_IMP_L));   // -1: not measured yet
}

bool haptic_wait_idle(int timeout_ms)
{
    if (!haptic_present()) return true;
    for (int t = 0; t < timeout_ms; t += 10) {
        vTaskDelay(pdMS_TO_TICKS(10));   // first: lets the task take a just-queued pattern
        if (!s_busy && !uxQueueMessagesWaiting(s_q)) return true;
    }
    return false;
}
