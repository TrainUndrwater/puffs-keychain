// An animated drawing's frame as the player wants it (29 Dec). A GIF's frame is already one byte a pixel into a 256-colour palette. Making a JPEG of
// it took 3.5 s a drawing, and every time round the player unpacked that JPEG again (265-328 ms a frame in a call: 1.0
// to 1.4 fps, where the drawing moves at 5). So the frame is kept as it came: NN.idx = 256 RGB565 colours (512 bytes),
// then 464 x 464 bytes. Playing it is a card read and a look-up a pixel. No hardware here: tests/host/test_clip8.py.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CLIP8_SIDE  464                                   // the only size kept this way (the player's own, CAM_ALERT_PX)
#define CLIP8_PAL   512
#define CLIP8_BYTES (CLIP8_PAL + CLIP8_SIDE * CLIP8_SIDE)   // 215,808

typedef struct {
    uint16_t pal[256];
    uint16_t *out;               // side x side RGB565
    int side;
    size_t at;                   // bytes of the file so far
    // a smaller picture (352 px when PSRAM is tight): two source rows, each brought to the width, mixed down the page
    uint8_t line[CLIP8_SIDE];
    uint32_t row[2][CLIP8_SIDE];
    int sy, oy;                  // source rows in, rows made
} clip8_t;

void clip8_palette(const uint8_t *rgb888, uint16_t *pal565);   // 256 colours
void clip8_begin(clip8_t *c, uint16_t *out, int side);         // side at most CLIP8_SIDE
bool clip8_feed(clip8_t *c, const uint8_t *p, size_t n);       // the file's next bytes, any split; false: more than a frame
bool clip8_whole(const clip8_t *c);                            // every byte came, every row is made
