// music_ask_card.h: see music_ask_logic.h. LVGL task or display lock held, but for the two marked
#pragma once
#include "lvgl.h"
#include "music_ask_logic.h"
lv_obj_t *music_ask_card_create(lv_obj_t *parent, unsigned number, const char *asked);   // number 0: an old one
bool music_ask_card_up(void);          // any task: the latest request's card is in Messages, and Messages is up
lv_obj_t *music_ask_card_last(void);    // the newest card, or NULL
void music_ask_card_look(void);        // once more now (the test's made-up states)
lv_obj_t *music_ask_ring(lv_obj_t *on, int d, int w, uint32_t col, uint32_t track);   // a ring that turns while it's seen; deleted with what it's on
