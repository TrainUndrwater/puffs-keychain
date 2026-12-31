// A drawing as home (home_drawing.c, 29 Dec): the bytes of the face file made of it, with no card or screen in them.
// Host-tested (tests/host/test_home_picker.py). The file is a face's (tools/sprites_to_sd.py): version 2 (RGB565) for a
// still, version 3 (a byte a pixel, one palette) for a moving one whose frames share their colours. Each row holds only
// what the round glass shows of it: a fifth less to read and to send.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HD_SIDE      464          // GALLERY_GLASS
#define HD_STILL_MS  100          // a one-frame file's loop: its player reads it once (sprites.c still_on)

typedef bool (*hd_put_t)(void *ctx, const void *p, size_t n);
void hd_span(int y, int *x0, int *n);                              // the part of row y on the glass
void hd_name(uint32_t id, bool moving, char *out, size_t n);       // its folder: ".d00000012", moving ".m00000012"
long hd_id(const char *name, bool *moving);                        // back again; -1: not one of these
bool hd_head(hd_put_t put, void *ctx, int frames, int loop_ms, const uint16_t *pal);   // pal: 256 colours, version 3; NULL: version 2
bool hd_frame(hd_put_t put, void *ctx, const void *px, bool bytes);   // HD_SIDE square; bytes: a byte a pixel, else RGB565
