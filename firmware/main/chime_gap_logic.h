#pragma once
// A chime's underruns (27 Dec 16:59: the start chime choppy just after a restart, the call starting beside it). The
// I2S driver's "send queue overflowed" event (on_send_q_ovf) fires once for each DMA buffer played with nothing new
// written into it: a gap of one buffer (16 kHz stereo, 240 frames: 15 ms). The ISR counts them; before each piece the
// chime task takes the count since the last piece. One battery.log line per chime: "chime: N pieces, gaps G, worst W
// ms". Pure: tests/host/test_chime_gap.py
#include <stdint.h>

typedef struct { int pieces, gaps; uint32_t worst_bufs; } chime_gap_t;
void chime_gap_piece(chime_gap_t *g, uint32_t empty_bufs);   // before a piece: empty buffers played since the last one
int chime_gap_worst_ms(const chime_gap_t *g, uint32_t buf_bytes, int rate);   // stereo 16-bit buffers
// The cushion (revised 27 Dec): how many samples of the chime go to the speaker before a call goes on (the rest is
// written while the call starts). Its whole length if shorter
int chime_cushion_samples(int n, int rate, int cushion_ms);
