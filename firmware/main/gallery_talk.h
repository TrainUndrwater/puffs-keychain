// A talk about a drawing (29 Dec): the drawing as your own first message in Messages, one battery.log line a talk, and the silent practice.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdkconfig.h"
#include "gallery_talk_logic.h"

struct _lv_obj_t;
void gallery_talk_begin(uint32_t id, bool over, bool moving);   // gallery_call_room: a call starts (id 0: not about a drawing)
void gallery_talk_count(gt_count_t what);          // any task; nothing outside a talk about a drawing
void gallery_talk_messages(void);                  // Messages opened for it
void gallery_talk_end(const char *how, unsigned turns, unsigned int_kb, unsigned blk_kb, unsigned ps_kb);   // the call is over: its line

// Its bubble (display lock held). mine: the pixels made ahead, from the thumbnail in RAM (NULL: read off the card later)
void gallery_talk_mine(uint32_t id, const uint16_t *thumb);
struct _lv_obj_t *gallery_talk_bubble(struct _lv_obj_t *row, uint32_t id, int r);   // in your row, first in it
void gallery_talk_mine_room(void);                 // Messages hid: the pixels go (read again when it's back on the glass)
void gallery_talk_look(void);                      // draw_tick, no lock: a bubble in view without its pixels gets them

// "gtalk <rounds>" (1-5; 0: just the sample drawings alone in the Gallery for a minute and a half): the whole thing with no mic, no sound, no OpenAI and no mail, still and moving (its own task)
bool gallery_talk_practice(int rounds);
