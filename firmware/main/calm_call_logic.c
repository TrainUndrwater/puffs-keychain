#include "calm_call_logic.h"

bool calm_call_live(int live_state) { return live_state >= 1 && live_state <= 3; }
bool calm_face_back_held(bool call_live, bool face_out, bool sheet_covers_home, bool fold_settling)
{
    return face_out && ((call_live && sheet_covers_home) || fold_settling);
}
bool calm_fold_settling(int64_t started_ms, int64_t ended_ms, int64_t now_ms)
{
    if (!started_ms) return false;
    if (ended_ms) return now_ms - ended_ms < CALM_FOLD_SETTLE_MS;
    return now_ms - started_ms < CALM_FOLD_MAX_MS;
}
bool calm_iram_take_ok(bool call_live) { return !call_live; }
bool calm_connecting(int live_state) { return live_state == 1; }
bool calm_rows_held(bool call_live, int above_px) { return call_live && above_px > CALM_ROWS_NEAR_PX; }
bool calm_back_waits(int64_t back_ms, int64_t moved_ms, int64_t now_ms)
{
    if (now_ms - back_ms >= CALM_BACK_MAX_MS) return false;
    return now_ms - (moved_ms > back_ms ? moved_ms : back_ms) < CALM_BACK_STILL_MS;
}
