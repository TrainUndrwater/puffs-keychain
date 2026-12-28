#pragma once
// "Weak Wi-Fi" on home (26 Dec): the problem capsule (avatar_set_status) says so only when the signal
// really is weak, held so it doesn't flicker. Weak: an unbroken run of readings at or under
// WIFI_WEAK_DBM, at least WIFI_WEAK_N of them over at least WIFI_WEAK_MS. Clear again only after
// WIFI_OK_N readings in a row at or over WIFI_OK_DBM (between the two: it stays as it was).
// Off Wi-Fi, or the screen not awake (zzz and the dot, where Wi-Fi naps by design): never shown, and
// the readings start again. Anything else in the capsule (the Mac, an error, a call) wins.
// Host-tested (tests/host/test_wifi_weak.py).
#include <stdbool.h>
#include <stdint.h>
#define WIFI_WEAK_DBM  (-82)
#define WIFI_OK_DBM    (-78)
#define WIFI_WEAK_N    3
#define WIFI_WEAK_MS   30000
#define WIFI_OK_N      2
#define WIFI_WEAK_EVERY_MS 10000   // main.c reads the signal this often while awake
#define WIFI_WEAK_TEXT "Weak Wi-Fi. Answers may be slow"
typedef struct { bool weak; uint8_t run, ok_run; int64_t run_at; } wifi_weak_t;   // all zero: nothing heard yet
// one reading. rssi 0 = none; on = connected and the screen awake. Returns the held state.
bool wifi_weak_feed(wifi_weak_t *w, int rssi, bool on, int64_t now_ms);
// the capsule shows "Weak Wi-Fi": weak, and nothing more important there (another message, the Mac
// unreachable, a call or an ask)
bool wifi_weak_pill(const wifi_weak_t *w, bool other_shown, bool mac_down);
