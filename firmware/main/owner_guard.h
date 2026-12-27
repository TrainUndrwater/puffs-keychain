// Remote tests give way to the owner
// After any real touch, button, undock or call, /api/show (remote wake, show, stroke,
// replay) and the screen pass are refused for OWNER_GUARD_MS, said once. Real camera alerts and sync never pass here.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#define OWNER_GUARD_MS (2 * 60 * 1000)
void owner_mark(const char *what);           // any task: the owner did something (a button, the dock, a call)
bool owner_guard_refuse(const char *step);   // a remote step: true = refused (the owner used Puffs in the last 2 min)
bool owner_guard_logic(int64_t now, int64_t last_owner, int64_t last_touch);   // host-tested
