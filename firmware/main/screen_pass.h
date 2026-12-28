#pragma once
// One light screen pass on the keychain itself (owner, 19 Dec 4:00 PM: "swipe through each key screen"):
// armed from the Mac (tools/screen_pass.py -> the bridge, which says so in its answer to the battery.log push),
// run only after 2 minutes untouched, outside the quiet hours. It opens screens and drags (never a tap, never
// across a control), plays nothing, asks nothing, changes no setting; each step's frame rate goes to
// battery.log as "st ..." lines, which reach the Mac at the next push.
#include <stdbool.h>
void screen_pass_arm(void);       // the bridge asked
#define SCREEN_PASS_MAX_ROUNDS 20
void screen_pass_set_rounds(int n);   // a soak: "ok selftest N" (bridge), N rounds of the same steps; 1 after each run
void screen_pass_poll(void);      // main loop: start it when armed and the keychain is idle
bool screen_pass_running(void);
#include <stdint.h>
int screen_pass_may_start(int64_t armed_ms, bool on_battery);   // 0 starts; -1 off the charger, -2 armed > 10 min: dropped
