// Real-use numbers for the battery log (owner's Watch face, 18 Dec): a few short lines, written in
// the LVGL task when a gesture ends (or once a minute), taken by main's power loop and written to
// battery.log, which the bridge copies to the Mac every 30 min. No serial (it resets the keychain).
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

void use_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // one line; dropped (and counted) if 24 wait
void use_log_keep(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // a call's few lines: 16 places of their own past the 24
// A remote command just ran (sync.c h_show): lines end in " #t" for a minute after the last one, or until a real finger
int64_t use_log_test_ms(void);
bool use_log_testing(void);            // a remote test just now, and nobody has touched Puffs since: its lines end in #t   // the last remote step, ms since boot (0: none)
void use_log_test(void);
#define USE_LOG_TEST_MS 60000
bool use_log_take(char *out, size_t n);                                      // the oldest line, if any
