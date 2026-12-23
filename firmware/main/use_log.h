// Real-use numbers for the battery log (owner's Watch face, 18 Dec): a few short lines, written in
// the LVGL task when a gesture ends (or once a minute), taken by main's power loop and written to
// battery.log, which the bridge copies to the Mac every 30 min. No serial (it resets the keychain).
#pragma once
#include <stdbool.h>
#include <stddef.h>

void use_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // one line; dropped (and counted) if 24 wait
bool use_log_take(char *out, size_t n);                                      // the oldest line, if any
