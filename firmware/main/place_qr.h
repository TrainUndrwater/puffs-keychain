// place_qr.h: the directions QR code's pixels (owner, 22 Dec 3:42 PM), made at tap time from LVGL's qrcodegen.
// L8, 0 dark / 255 light, a 2-module quiet zone, whole pixels a module, about PLACE_QR_PX square (place_qr_side).
// No LVGL objects: host-tested (rendered, then scanned by the Mac's own reader).
#pragma once
#include <stddef.h>
#include <stdint.h>

// The pixels from alloc (PSRAM on Puffs), or NULL (too long, no memory). *side: its width and height.
// The work buffers come from alloc too and go back through release before it returns.
uint8_t *place_qr_l8(const char *text, int target, int *side, void *(*alloc)(size_t), void (*release)(void *));
