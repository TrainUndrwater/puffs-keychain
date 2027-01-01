// ui_slide.h: a whole screen that opens or closes goes as one picture of itself (29 Dec). Drawn once just before its first step, in one piece or in bands
// (ui_shot.h), laid over the live screen and moved with it; the live screen shows again where it lands. No room for it, or a
// call that needs the room: no picture, and the screen moves live. Messages, Music and every app use this one (nav.c);
// Alerts and Now have their own of the same kind (watch.c). LVGL task / display lock held.
#pragma once
#include "ui_shot.h"
#define UI_SLIDE_ONE_KB   450   // a free piece this big: one picture (RGB565 466 x 466 is 424 KB)
#define UI_SLIDE_FLOOR_KB 160   // in bands, or in a call, PSRAM keeps this much besides, for the slide's second (31 Dec: at 320 a talk with
                                // 713 KB free slid live at 9 fps; in bands it keeps 288)
typedef struct { ui_shot_t pic; lv_obj_t *over; } ui_slide_t;
int ui_slide_bands(bool call);                                               // how many pieces there is room for; 0: none
bool ui_slide_take(ui_slide_t *s, lv_obj_t *of, lv_obj_t *on, int bands);    // of's picture, shown as a child of `on`; false: nothing kept
void ui_slide_drop(ui_slide_t *s);                                           // gone, and its memory back
