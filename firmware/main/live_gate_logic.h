#pragma once
// A call's memory waits for a sheet's opening picture (26 Dec 7:37 PM: a call from Messages' record screen started
// as Messages opened as one 432 KB picture; PSRAM fell to 8 KB and the call ended at once, "Couldn't get the call
// ready"). live_task asks this before the call's big pieces: wait for the sheet, then room (with or without a sheet:
// Music open and playing left 128 KB free, largest 62), else Alerts' picture goes, then the face's read-ahead (the
// face holds its frame) right after, one silent wait, and only then the call fails. Pure: tests/host/test_call_gate.py
//
// The piece it needs (27 Dec 2:10 PM, three calls from home with a face playing left PSRAM in pieces, largest 54 KB;
// the next two failed on 128 KB): the call's three big buffers are taken once and kept (live_task), so after the
// first call no 128 KB piece is taken again. It asks for the biggest piece still to be taken, and at least
// LIVE_GATE_CONN_KB for the connection (calls ran with largest 31-34 KB at their low that day)
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LIVE_GATE_SHEET_MS 700   // the most a call waits for a sheet to settle and its picture to go (a full open: ~700 ms)
#define LIVE_GATE_RETRY_MS 500   // after the face's read-ahead is asked to go: the most it waits once more (silently)
#define LIVE_GATE_FREE_KB  300   // PSRAM a call needs free: TLS, WebRTC's caches, the Mac's line (calls' low 260-860 KB)
#define LIVE_GATE_BLOCK_KB 128   // the call's biggest buffer (live_logic.h LIVE_EARLY_CAP), while it isn't kept yet
#define LIVE_GATE_CONN_KB  48    // the connection's biggest pieces (TLS records 16 KB each), once the buffers are kept

typedef enum { LIVE_GATE_WAIT, LIVE_GATE_GO, LIVE_GATE_FREE_WARM, LIVE_GATE_FREE_FACE, LIVE_GATE_FAIL, LIVE_GATE_STOPPED } live_gate_t;
typedef struct {
    bool stop;            // hung up (s_stop)
    bool sheet_busy;      // a sheet is moving or still holds its opening picture
    int waited_ms;        // since the gate began
    bool warm_freed;      // Alerts' picture and the pool's spares were freed (after LIVE_GATE_FREE_WARM)
    bool face_freed;      // the face's read-ahead was let go and the face holds (after LIVE_GATE_FREE_FACE)
    int since_free_ms;    // since the last of those
    size_t free, largest; // PSRAM now, bytes
    size_t need_block;    // the biggest piece the call still takes (live_gate_block); 0: LIVE_GATE_BLOCK_KB
} live_gate_in_t;
live_gate_t live_gate(const live_gate_in_t *in);
// the piece the gate asks for: early_kept, the 128 KB first-words buffer is already the call's; ring/sdp the same
size_t live_gate_block(bool early_kept, bool ring_kept, bool sdp_kept, size_t ring_bytes, size_t sdp_bytes);

// The kept buffers back after a call (27 Dec: after the first callsim PSRAM stayed 307/240 KB instead of 484/368, the
// ~176 KB kept for good; Pals' 270 px previews and Alerts' list then found no room): kept LIVE_KEEP_GRACE_MS for a
// quick redial, then freed (live_keep_tick). A call in the grace takes them as they are; a later one takes them again,
// largest first (the 128 KB first-words buffer, the ring's 32, the SDP's 16), the gate asking for what's missing
#define LIVE_KEEP_GRACE_MS 20000
// ended_ms: when the last call ended (0: none since they were freed or taken); true: free them now
bool live_keep_due(int64_t ended_ms, int64_t now_ms);

// callsim's internal RAM (iram-2): a real call's take, as pieces of the sizes it dips by. From the newest real call in
// battery.log (27 Dec 19:41, by itself): internal from 26 KB, low/blk at open 24/7, oai 9/7, connect 5/7, talk 0/7, so
// 26 KB in pieces no bigger than the 7 KB largest block: open 2; the TLS handshake 15 (6+5+4); connect 4; talk 5 (I2S
// and WebRTC, 3+2). A piece is skipped when it would leave internal free under LIVE_SIM_INT_FLOOR_KB (never the last
// few KB: the sim must not starve the system); what was skipped is logged ("callsim: short by N KB").
#define LIVE_SIM_INT_FLOOR_KB 8
#define LIVE_SIM_INT_N 7
extern const uint8_t live_sim_int_kb[LIVE_SIM_INT_N];
// true: take a piece of block bytes with free_now internal free (it leaves at least floor bytes)
bool live_sim_int_take(size_t free_now, size_t block, size_t floor);
