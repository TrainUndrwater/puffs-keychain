// The echo canceller's cleaned-audio FIFO (17 Dec, two crashes playing a voice in Settings): the
// canceller hands back chunks of its own size (256 samples at 16 kHz) while the mics take 320-sample
// frames out, one per frame, so the FIFO can stand at more than a frame when the next chunk lands.
// The old buffer (one chunk + one frame) was then overrun by up to 64 samples into the next PSRAM
// block, and the next allocation crashed on the broken heap. Now the buffer holds two chunks + two
// frames (the most it can reach is one chunk + two frames), and a push never writes past it: if it
// ever would, the oldest samples go first.
#pragma once
#include <stdint.h>
#include <string.h>

static inline int aec_fifo_cap(int chunk, int frame) { return 2 * chunk + 2 * frame; }

// appends k samples to buf (n held, cap room); returns the new count, never above cap
static inline int aec_fifo_push(int16_t *buf, int cap, int n, const int16_t *x, int k)
{
    if (k > cap) { x += k - cap; k = cap; }
    if (n + k > cap) {
        int drop = n + k - cap;
        memmove(buf, buf + drop, (size_t)(n - drop) * sizeof(int16_t));
        n -= drop;
    }
    memcpy(buf + n, x, (size_t)k * sizeof(int16_t));
    return n + k;
}
