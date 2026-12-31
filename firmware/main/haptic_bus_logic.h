// The haptic bus's recovery: pure, so the host tests can drive it with fakes.
//
// 27 Dec 20:03: from the first I2C timeout on the DA7280's own bus every buzz failed, its stop included, until
// a reboot ("haptics crashed"). After a dropped buzz whose stop write failed too: the driver's own reset
// (i2c_master_bus_reset) first, then a check that the chip answers; if not, the bus and device are made anew (as at
// boot: freed, the lines clocked free, a new controller and interrupt on the haptic task's core) and checked again.
// haptic.c runs the whole of it on the haptic task with s_bus_mx held (bus_recover_after_timeout).
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int (*reset)(void *ctx);     // the driver's bus reset: 0 ok
    int (*probe)(void *ctx);     // the chip answers (CHIP_REV read back): 0 ok
    int (*rebuild)(void *ctx);   // bus and device deleted and made again: 0 ok
    void *ctx;
} hb_recover_ops_t;
enum { HB_REC_NONE = 0, HB_REC_RESET = 1, HB_REC_REBUILT = 2 };
int hb_recover(const hb_recover_ops_t *o);   // which step brought the chip back (HB_REC_NONE: neither)

// 28 Dec: a recovery whose rebuild failed left haptics off until a reboot (s_dev NULL, every buzz turned away). Now
// the next buzz asked for brings another try (on the haptic task, s_bus_mx held, the haptic bus only), at most every
// HB_RETRY_MS from the failure or the last try. Logged "buzz: bus back after N tries" / "buzz: bus still down (try N)".
#define HB_RETRY_MS 10000
typedef struct { bool down; int64_t last_ms; int tries; } hb_retry_t;
void hb_retry_down(hb_retry_t *r, int64_t now_ms);    // the rebuild failed: down from now (tries counted afresh)
bool hb_retry_due(hb_retry_t *r, int64_t now_ms);     // a buzz is wanted while down: true = try now (counted)
int hb_retry_done(hb_retry_t *r, bool back);          // the try's outcome: its number; back ends the down state

// Finding the DA7280 at boot (27 Dec: on 3 of ~8 boots after an OTA software reset it never answered, so no buzz
// for the whole boot). The chip keeps its power through the ESP's reset, so a transfer cut mid-byte can leave it
// holding SDA low, or wedged until it is clocked and reset. Try 1 runs on the boot path as before (one look, a bus
// clear first); tries 2..HP_BOOT_TRIES run on a one-shot core-1 task over the first ~10 s (never app_main), waiting
// hp_boot_gap_ms(n) before try n. After that window only a wanted buzz asks again (that buzz is dropped, the caller
// never waits): at most once every HP_LATE_GAP_MS and HP_LATE_PER_HOUR times an hour. A probe never plays anything.
#define HP_BOOT_TRIES 7
#define HP_LATE_GAP_MS 10000
#define HP_LATE_PER_HOUR 6
int hp_boot_gap_ms(int n);   // the wait before boot try n (2..HP_BOOT_TRIES), -1 outside the window

typedef struct {
    int (*probe)(void *ctx, int n);   // one look, try n: 0 = it answered
    void (*wait)(void *ctx, int ms);
    void *ctx;
} hp_boot_ops_t;
int hp_boot_run(const hp_boot_ops_t *o, int first);   // tries first..HP_BOOT_TRIES: the try that found it, 0 = none

typedef struct { bool armed; int64_t last_ms, hour_ms; int in_hour, total; } hp_late_t;
void hp_late_arm(hp_late_t *l, int64_t now_ms);   // the boot window ended without the chip: buzzes may ask from now
bool hp_late_due(hp_late_t *l, int64_t now_ms);   // a buzz wanted: true = look once more now (counted)

// Bus clear before a look: SCL clocked while SDA reads low, at most HP_CLEAR_MAX times, then a STOP. Lines resting
// high: nothing sent. SCL itself held low: nothing a master can do, so nothing sent either.
#define HP_CLEAR_MAX 9
enum { HP_CLEAR_STUCK = -1, HP_CLEAR_DONE = 0, HP_CLEAR_PULSE = 1 };
int hp_clear_next(int pulses, int sda, int scl);   // after `pulses` clocks, with the lines as read now
