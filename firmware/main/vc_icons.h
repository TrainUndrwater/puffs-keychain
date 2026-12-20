// vc_icons.h: crisp glyphs (Material Symbols Rounded, filled), A8 at the exact size they're drawn
// (tools/make_vc_icons.py). Draw with image_recolor (white): LVGL's A8 fast path, no scaling.
#pragma once
#include "lvgl.h"

extern const lv_image_dsc_t vc_icon_mic;       // 36 x 36: the mic on Messages' frosted button
extern const lv_image_dsc_t vc_icon_arrow;     // 30 x 30: the send arrow
