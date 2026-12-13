// audio_logic: the pure decisions behind audio.c, kept apart so the host tests can compile them.
#include <stddef.h>
#include <stdint.h>

// The question buffer (owner's card, 13 Dec): the full length when PSRAM's largest piece has room
// for it and spare; otherwise as much as fits, but never under min (0: no buffer at all).
size_t audio_ptt_size(size_t want, size_t largest, size_t spare, size_t min)
{
    if (largest >= want + spare) return want;
    size_t fit = largest > spare ? largest - spare : 0;
    return fit >= min ? fit : 0;
}

// Chimes are kept as one channel and doubled as they play (13 Dec: both channels were always
// the same samples, stored twice). st gets n frames: left = right = m[i].
void audio_mono_to_stereo(const int16_t *m, int16_t *st, size_t n)
{
    for (size_t i = 0; i < n; i++) st[2 * i] = st[2 * i + 1] = m[i];
}
