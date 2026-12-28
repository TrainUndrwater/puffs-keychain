#pragma once
// Long-lived PSRAM pieces that come and go (the face's read-ahead blocks, the call's kept buffers, the last-resort
// block, the big Z) taken from the top of PSRAM's highest free block, not the big block's bottom (27 Dec 3:34-3:38
// PM: six callsim rounds with Pals and Music between them, PSRAM's largest 424, 328, 328, 244, 244, 228 KB, 180 KB on
// the Z's after, 544 only once the dot let the big Z and the read-ahead go: those pieces, freed and taken again, came
// back at the bottom of the big free block each time while a few KB of small pieces took their old places, so the big
// block's bottom crept up a piece at a time). The heap (TLSF) gives a request the front of the block it picks and
// keeps the tail free, so: the highest free block that holds the piece is found (a walk), a filler takes it but for
// the piece's size, the piece takes all that's left (its top), the filler goes back. Freed, the pieces leave room at
// PSRAM's top, next to each other and to the big block; taken again, they go back there.
// Pure: tests/host/test_psram_top.py
#include <stddef.h>

#define PSRAM_TOP_SPARE (16 * 1024)   // the block must be this much more than the piece, else a plain ask
#define PSRAM_TOP_PAD   64            // bytes for the heap's own headers (poisoning, owner) on each ask
#define PSRAM_TOP_HDR   4             // the heap's block header

typedef struct { size_t fill, ask; } psram_top_plan_t;   // fill 0: a plain ask of n
size_t psram_top_round(size_t n);                        // what the heap (TLSF, 32 lists a power of two) makes of n
psram_top_plan_t psram_top_plan(size_t block, size_t n); // block: the free block's size (the walk's); ask >= n
