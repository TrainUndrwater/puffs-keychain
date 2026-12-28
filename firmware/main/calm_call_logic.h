// Calm under a call (28 Dec, 19:06: the face came back mid-call behind Messages and internal RAM fell to 11 KB, block
// 3). Pure logic, host-tested (tests/host/test_calm_call.py, test_tell_fold_calm.py)
#pragma once
#include <stdbool.h>
#include <stdint.h>

// A call is live: connecting, listening or looking (live_state_t's values 1..3), not off or ended
bool calm_call_live(int live_state);
// The face's return (its frames back after the camera player or an app's lend, or its lent block after a camera
// still) waits only while a call is live AND Messages or the drawer covers home whole, or while the Tell Puffs fold out
// of the camera player moves or settles (Messages rises over home then). A call from home keeps the face moving
// (nothing out: nothing held); home in sight again, the call over or the fold settled, and the return goes on at once
bool calm_face_back_held(bool call_live, bool face_out, bool sheet_covers_home, bool fold_settling);
// The 8 KB card-read buffer and the JPEG library's ~9 KB of tables: not taken from internal RAM while a call is live
// (one already held stays: a face moving under a call from home keeps its reads as they are)
bool calm_iram_take_ok(bool call_live);
// A call connecting (live_state_t 1): the face gives back what it holds in internal RAM (its 8 KB card-read buffer, the
// JPEG decoder's tables) so the call's own asks get it first (28 Dec 19:40:48: the face back after Music took the
// buffer, internal largest 8 KB, 103 failed 8192 B asks, connect took 10 s). The face keeps moving, reading straight in
bool calm_connecting(int live_state);
// The Tell Puffs fold (28 Dec 19:06:17: 2269 kpx a frame, ~3x normal, with the face coming back and Messages' older
// rows built under it): moving from started_ms until ended_ms (0: not yet), then settling CALM_FOLD_SETTLE_MS more. One
// never ended counts at most CALM_FOLD_MAX_MS (the player cuts a slow fold at 4 s): never a face held for good
#define CALM_FOLD_SETTLE_MS 400
#define CALM_FOLD_MAX_MS    4500
bool calm_fold_settling(int64_t started_ms, int64_t ended_ms, int64_t now_ms);
