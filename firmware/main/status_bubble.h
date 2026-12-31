// status_bubble.h: the button at the top of Music (status_bubble_logic.h). LVGL's lock held for all of it
#pragma once
#include "lvgl.h"
#include "status_bubble_logic.h"

lv_obj_t *sb_icon(lv_obj_t *parent, ui_bar_t what);         // the round icon
int sb_text_w(const char *t);                               // its words' font
// What there is to say now: its kind, and its words (each shorter way after a '\n'). Not what home alone says
ui_bar_t ui_status_says(char *out, size_t n, unsigned *version);

// What's going on, over the speakers. It takes the touch in its own shape only
typedef struct { lv_obj_t *box, *say, *say_icon, *say_l, *rooms, *rooms_icon, *rooms_x, *rooms_l; int what, w0, h0, w1, h1; char words[64]; } sb_music_t;
void sb_music_build(sb_music_t *b, lv_obj_t *page);
void sb_music_rooms(sb_music_t *b, const char *first, const char *second, int count);
void sb_music_zero(sb_music_t *b, bool zero);               // the volume is at 0: its speaker crossed out
void sb_music_say(sb_music_t *b, ui_bar_t what, const char *ways, bool grow);   // grow: it's seen, so it springs to its new size
bool sb_music_has(const sb_music_t *b, int x, int y);       // a point of the glass
