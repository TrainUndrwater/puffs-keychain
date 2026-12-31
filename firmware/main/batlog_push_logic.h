#pragma once
#include <stdint.h>
#include <stdbool.h>
// battery.log to the Mac at the keychain's own pace (coordinator, 19 Dec 4:00 PM: the Mac's 30-minute copy
// can't reach a resting keychain): what goes to the card also waits here until the bridge has it (POST
// /batlog). The buffer keeps the newest whole lines when the bridge is away a long time. Host-tested
// (tests/host/test_batlog_push.py).
#define BATLOG_PUSH_CAP 15360   // over an hour of ticks (~210 bytes each: the night's check is hourly); the bridge takes 16 KB
#define BATLOG_PUSH_EVERY_MS 120000
// ...or once half the buffer waits (28 Dec: a busy minute writes 15 KB, two went between posts, so the first of them
// never reached the Mac: 8:50:16-8:51:30, a call's own lines among them)
#define BATLOG_PUSH_FULL_MS 20000
int batlog_push_add(char *buf, int n, int cap, const char *text);   // buf holds n bytes (and a 0); the new n
int batlog_push_drop(char *buf, int n, int k);                      // the first k bytes went out; the new n
int batlog_push_flush(char *buf, int n, int cap, const char *text, int sent, bool busy, int *skipped);   // drop sent, then add
bool batlog_push_due(int waiting, int cap, int64_t since_ms, bool last_ok);   // 2 minutes, or half full (the bridge there)
