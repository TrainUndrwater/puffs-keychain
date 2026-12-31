#include "live_gate_logic.h"

live_gate_t live_gate(const live_gate_in_t *in)
{
    if (in->stop) return LIVE_GATE_STOPPED;
    if (!in->warm_freed && in->sheet_busy && in->waited_ms < LIVE_GATE_SHEET_MS) return LIVE_GATE_WAIT;   // its picture goes as it settles
    size_t block = in->need_block ? in->need_block : (size_t)LIVE_GATE_BLOCK_KB * 1024;
    if (in->free >= LIVE_GATE_FREE_KB * 1024 && in->largest >= block) return LIVE_GATE_GO;
    if (!in->warm_freed) return LIVE_GATE_FREE_WARM;
    if (!in->face_freed) return LIVE_GATE_FREE_FACE;   // asked at once after Alerts' (freed then and there): the call
                                                       // matters more than the face moving
    return in->since_free_ms < LIVE_GATE_RETRY_MS ? LIVE_GATE_WAIT : LIVE_GATE_FAIL;   // the silent retry: the player
                                                                                      // lets its ring go at its next pass
}

size_t live_gate_block(bool early_kept, bool ring_kept, bool sdp_kept, size_t ring_bytes, size_t sdp_bytes)
{
    size_t b = early_kept ? (size_t)LIVE_GATE_CONN_KB * 1024 : (size_t)LIVE_GATE_BLOCK_KB * 1024;
    if (!ring_kept && ring_bytes > b) b = ring_bytes;
    if (!sdp_kept && sdp_bytes > b) b = sdp_bytes;
    return b;
}

bool live_keep_due(int64_t ended_ms, int64_t now_ms)
{
    return ended_ms > 0 && now_ms - ended_ms >= LIVE_KEEP_GRACE_MS;
}

const uint8_t live_sim_int_kb[LIVE_SIM_INT_N] = { 2, 6, 5, 4, 4, 3, 2 };   // 26 KB: open, TLS x3, connect, talk x2

bool live_sim_int_take(size_t free_now, size_t block, size_t floor)
{
    return free_now >= floor && free_now - floor >= block;
}
