// ui_frost.h: a round frosted-glass button, as iOS (owner, 19 Dec 3:15-3:30 PM): what is under it shows
// through blurred and tinted, with a 1 px rim and a white glyph. One library for every frosted button
// (Messages' mic, the home mic).
//
// Speed: the blur (vc_frost, voicechat_logic.c, host-tested) runs only when the button's area is
// drawn at all, i.e. when what's under it moved (a scrolled bubble, a pal frame over it): never on a
// still screen. One 3 x 58 x 58 work area in PSRAM, shared, made on first use.
#pragma once
#include "lvgl.h"
#include <stdint.h>

typedef struct {
    uint32_t tint;      // the glass's colour (RGB)
    uint8_t tint_a;     // how much of it over the blurred background (0..255)
    uint8_t blur;       // box radius, two passes (0: a flat tint, no blur)
    uint8_t rim_opa;    // the 1 px white rim
} ui_frost_look_t;

// A d x d round frosted button on parent, centred on cx,cy, with glyph (A8, drawn white) in the middle.
// d at most 64. Hidden until shown; clickable.
void ui_frost_release(void);   // the shared blur area back (Classic); made again at the next frosted draw
// Pressed: a white disc with a dark glyph while the finger is on it (owner 20 Dec 6:57 PM), for both mics.
void ui_frost_press_white(lv_obj_t *button);
lv_obj_t *ui_frost_button(lv_obj_t *parent, int d, int cx, int cy, const lv_image_dsc_t *glyph, const ui_frost_look_t *look);
