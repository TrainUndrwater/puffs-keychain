#pragma once
// An install turned down for memory while Puffs rests (26 Dec, night: Music was left open, docked in the Z's, and the
// fetch's 128 KB piece wasn't there, PSRAM's largest block 108 KB): the open app closes back to home, as a pull down
// closes it, and the install is tried once more. Only all of these: the screen not awake (the Z's or the dot), no
// touch, press, raise or ask for OTA_REST_IDLE_MS, on the charger, an app open (something to give back), no ask or
// answer, no call, no camera player or clip, no note recording, and not tried already for this build.
// Host-tested (tests/host/test_ota_mem_retry.py).
#include <stdbool.h>
#include <stdint.h>
#define OTA_REST_IDLE_MS (2 * 60 * 1000)
#define OTA_REST_CLOSE_MS 3000   // main's loop closes the app within this (a pass is ~100 ms)
#define OTA_REST_SETTLE_MS 3000  // then at most this for the room to come back (polled every 100 ms)
bool ota_mem_retry_ok(bool screen_awake, int64_t idle_ms, bool usb, bool app_open, bool talk_busy, bool live_busy,
                      bool cam_busy, bool note_recording, bool tried);

// The face's frame blocks borrowed while resting (26 Dec, night: docked in the Z's, the face held both fixed frame
// blocks, PSRAM's largest 74 KB, "ota: failed, no memory"; opening Gallery remotely lent them and it went through).
// Borrowed only with the screen not awake (the Z's, the dot or dark: a full black cover, nobody sees the face), no
// touch for OTA_REST_IDLE_MS, and a frame block not already free. Always given back when the pull ends.
// Host-tested (tests/host/test_ota_borrow.py).
bool ota_borrow_frames_ok(bool screen_awake, int64_t idle_ms, int fixed_free);
