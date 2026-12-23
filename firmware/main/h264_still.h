#pragma once
// One still from one H.264 keyframe, made small as it is decoded: for the Nest live view, which sends Main or High
// profile, 1080p on one camera, whatever Puffs asks for (measured 22 Dec 2026), while Espressif's decoder reads Constrained Baseline only and
// would keep whole 1080p pictures (3 MB each) in memory.
//
// A keyframe leans on nothing but itself, and inside it a block leans only on the row above and the block to its left.
// So one row of blocks is all that is ever held, and each row is averaged down into the small picture and forgotten.
// The deblocking filter is left out: the standard predicts from unfiltered pixels, so nothing drifts, and the average
// hides what it would have smoothed.
//
// Reads: 4:2:0, 8 bit, progressive, CABAC, 4x4 and 8x8 transforms, scaling lists, any number of slices. Anything else is refused by name.
// Plain C, host-tested against ffmpeg (tests/host/test_h264_still.py).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    STILL_OK,
    STILL_NO_KEYFRAME,    // no SPS, PPS and IDR slice in these bytes
    STILL_UNSUPPORTED,    // a kind of H.264 this doesn't read (still_why())
    STILL_BROKEN,         // the data doesn't add up, or ends early
    STILL_NO_MEMORY,
    STILL_STOPPED,        // row() said so
} still_err_t;

typedef struct {
    void *(*alloc)(size_t);         // PSRAM on Puffs
    void (*release)(void *);
    bool (*row)(void *ctx);         // after each row of blocks: let others run. false stops. May be NULL
    void *ctx;
    int max_w;                      // the picture is made smaller by a whole number until it is at most this wide
} still_cfg_t;

typedef struct {
    int w, h;                       // even, of the small picture
    uint8_t *i420;                  // w*h luma, then the two w/2*h/2 chroma planes. From alloc: the caller's to release
} still_pic_t;

// au: one access unit with start codes (as esp_peer hands it over). It is changed: escape bytes are taken out in place.
still_err_t h264_still(uint8_t *au, size_t len, const still_cfg_t *cfg, still_pic_t *out);
// Is there a keyframe (SPS, PPS and an IDR slice) in it? Changes nothing.
bool h264_still_is_key(const uint8_t *au, size_t len);
const char *still_why(void);        // the last refusal, in a few words, for the log
