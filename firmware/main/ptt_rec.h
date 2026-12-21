// A spoken question as it's recorded: 64 KB pieces taken as you talk, not one big buffer up front. That one took
// PSRAM's whole largest piece less 64 KB for every question, and with PSRAM in pieces it held as little as 7 s: the
// rest was cut off (20 Dec). Plain C, host-tested (tests/host/test_question_buffer.py).
// One writer (audio.c's capture task), one reader (talk.c, streaming it to the Mac while you talk): a piece is in
// place before n says there's anything in it.
#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PTT_PIECE  32768   // samples: 64 KB, ~2 s
#define PTT_PIECES 32      // 65 s
typedef struct ptt_rec {
    int16_t *piece[PTT_PIECES];
    _Atomic size_t n;      // samples recorded
    size_t max;            // no more than these
    bool full;             // no room for the next piece: what came after isn't in it
} ptt_rec_t;

typedef void *(*ptt_alloc_t)(size_t bytes);   // NULL: no room
void ptt_rec_reset(ptt_rec_t *r, size_t max);   // empty again; its pieces stay for the next words
bool ptt_rec_room(ptt_rec_t *r, ptt_alloc_t alloc);   // a piece for the next sample is there (taken now if not)
size_t ptt_rec_put(ptt_rec_t *r, const int16_t *s, size_t n, ptt_alloc_t alloc);   // how many went in
const int16_t *ptt_rec_at(const ptt_rec_t *r, size_t at, size_t want, size_t *run);   // from sample at: up to want in one run
void ptt_rec_drop(ptt_rec_t *r, void (*drop)(void *));   // every piece given back
