// note_icons.h: voice notes' glyphs (Material Symbols Rounded), A8 at the exact size drawn (tools/make_note_icons.py).
// Draw with image_recolor, as vc_icons.h.
#pragma once
#include "lvgl.h"

extern const lv_image_dsc_t note_icon_play, note_icon_pause;   // 40 x 40
extern const lv_image_dsc_t note_icon_back, note_icon_fwd;     // 44 x 44: the 15 s jumps
extern const lv_image_dsc_t note_icon_check;                   // 84 x 84: Saved
