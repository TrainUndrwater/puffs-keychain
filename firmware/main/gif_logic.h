// A small GIF decoder for animated drawings (owner OK'd "Build animated drawings on Puffs, as in this mockup?", 23 Dec
// 4:18 PM). OpenAI answers an animated ask with a GIF (9 frames, 200 ms each, 464 px); the draw task turns each frame
// into a JPEG for the camera player, and the GIF goes. No lv_gif: nothing decodes while it plays.
//
// It reads the GIF through a callback (a file on the SD card: the GIF is never held whole) and hands each frame's rows,
// top to bottom, as RGB888 the canvas's width. A frame that covers the whole canvas, isn't interlaced and has nothing
// under its transparent pixels but the background (the first frame, or the one before was disposed to background:
// what OpenAI sends) streams row by row, with no picture held. Any other frame needs a canvas (w x h RGB565, the
// caller's): with none, gif_decode stops with GIF_NEEDS_CANVAS and the caller may try again with one.
// The parts that need no hardware, compiled and tested on the Mac (tests/host/test_drawing_anim.py).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GIF_MAX_SIDE  1024                 // wider or taller than this: not ours
#define GIF_MAX_FRAMES 32
#define GIF_BG_RGB    0x000000             // transparent pixels with nothing under them: black, as the glass

typedef enum { GIF_OK = 0, GIF_BAD = -1, GIF_CUT = -2, GIF_TOO_BIG = -3, GIF_NEEDS_CANVAS = -4, GIF_STOPPED = -5 } gif_err_t;

typedef struct {
    size_t (*read)(void *ctx, uint8_t *buf, size_t n);                 // up to n bytes; 0: the end
    bool (*frame_begin)(void *ctx, int frame, int w, int h, int delay_ms);   // false: stop
    bool (*row)(void *ctx, int frame, int y, const uint8_t *rgb888);  // the canvas's width; false: stop
    bool (*frame_end)(void *ctx, int frame);                           // false: stop
    void *ctx;
    // Both set: a frame that streams comes as it is in the file, a byte a pixel, after its palette (256 RGB888 colours,
    // the transparent one already GIF_BG_RGB); row is then only for frames through a canvas. NULL: RGB888, as above
    bool (*palette)(void *ctx, int frame, const uint8_t *rgb888);      // after frame_begin; false: stop
    bool (*row8)(void *ctx, int frame, int y, const uint8_t *idx);     // false: stop
} gif_io_t;

// Its working memory (about 22 KB: put it in PSRAM). Nothing else is allocated
typedef struct {
    uint16_t prefix[4096];
    uint8_t suffix[4096], stack[4097];
    uint8_t gpal[768], lpal[768];
    uint8_t in[512];
    size_t in_n, in_at;
    bool eof;
    uint8_t row[GIF_MAX_SIDE * 3];
    int w, h, frames, delay_ms[GIF_MAX_FRAMES];
} gif_t;

// Every frame (at most max_frames) through io. canvas: w x h RGB565, or NULL. Frames done in gif_t.frames
gif_err_t gif_decode(gif_t *g, const gif_io_t *io, uint16_t *canvas, int max_frames);
const char *gif_err_text(gif_err_t e);
// its first bytes say GIF (GIF87a / GIF89a)
bool gif_magic(const uint8_t *p, size_t n);
