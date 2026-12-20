#pragma once
// The rest screen's big Z (avatar.c): the small Z's ARGB8888 picture (LVGL's order: B, G, R, A) scaled up
// once, bilinear on premultiplied colour (no dark fringe in the glow), into the same ARGB8888 the small Z's
// are drawn from (so the same outline, glow and colours, just bigger). Host-tested (tests/host/test_big_z.py).
#include <stdint.h>
void big_z_scale(const uint8_t *argb, int sw, int sh, uint8_t *out, int dw, int dh);
