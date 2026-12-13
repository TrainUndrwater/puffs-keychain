// audio_logic: the pure decisions behind audio.c, kept apart so the host tests can compile them.
#include <stddef.h>

// The question buffer (owner's card, 13 Dec): the full length when PSRAM's largest piece has room
// for it and spare; otherwise as much as fits, but never under min (0: no buffer at all).
size_t audio_ptt_size(size_t want, size_t largest, size_t spare, size_t min)
{
    if (largest >= want + spare) return want;
    size_t fit = largest > spare ? largest - spare : 0;
    return fit >= min ? fit : 0;
}
