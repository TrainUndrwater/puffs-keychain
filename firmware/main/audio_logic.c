// audio_logic: the pure decisions behind audio.c, kept apart so the host tests can compile them.
#include <stddef.h>
#include <stdint.h>

// Chimes are kept as one channel and doubled as they play (13 Dec: both channels were always
// the same samples, stored twice). st gets n frames: left = right = m[i].
void audio_mono_to_stereo(const int16_t *m, int16_t *st, size_t n)
{
    for (size_t i = 0; i < n; i++) st[2 * i] = st[2 * i + 1] = m[i];
}
