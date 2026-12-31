// clip8.h: an animated drawing's frames on the SD card (NN.idx, clip8_logic.h), written as its GIF comes in and read by
// the player. Whole sectors at a time through a small buffer the card can write straight into (8 KB of internal RAM, 4 KB
// in a call, only while there's 24 KB to spare after it; else PSRAM, where the card driver makes its own).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { int fd; uint8_t *buf; size_t cap, n; bool bad; } clip8_out_t;
bool clip8_out_open(clip8_out_t *o, const char *path);   // buf is kept from frame to frame: start with { .fd = -1 }
bool clip8_out_put(clip8_out_t *o, const void *p, size_t n);
bool clip8_out_close(clip8_out_t *o);                    // true: every byte is on the card
void clip8_out_free(clip8_out_t *o);                     // closed if it isn't; the buffer goes

// path into px, side x side RGB565 (one task at a time: the player's). stop: asked now and then, true to give up.
// read_us, draw_us: the card's time and the look-up's, added on. false: not there, cut short, or stopped
bool clip8_read(const char *path, uint16_t *px, int side, bool (*stop)(void *), void *arg, int *read_us, int *draw_us);
void clip8_read_free(void);                              // the clip is over: its buffers go
