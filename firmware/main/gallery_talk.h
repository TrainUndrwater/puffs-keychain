// A talk about a drawing (29 Dec): the drawing as your own first message in Messages, one battery.log line a talk, and the silent practice.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdkconfig.h"
#include "cam_alert_logic.h"   // MEDIA_BUBBLE_TAIL
#include "gallery_talk_logic.h"

struct _lv_obj_t;
void gallery_talk_begin(uint32_t id, bool over, bool moving);   // gallery_call_room: a call starts (id 0: not about a drawing)
void gallery_talk_count(gt_count_t what);          // any task; nothing outside a talk about a drawing
void gallery_talk_messages(void);                  // Messages opened for it
void gallery_talk_end(const char *how, unsigned turns, unsigned int_kb, unsigned blk_kb, unsigned ps_kb);   // the call is over: its line

// Its bubble (31 Dec):
// the picture itself, GALLERY_MINE square with Messages' own corners, at the right, its
// tail cut from it, in four parts (cam_alert_logic.h media_part, mirrored), each a plain blit as Messages scrolls.
// Display lock held. mine: made ahead from a side x side picture in RAM (px NULL: read off the card once it's in view)
#define GALLERY_MINE     274
#define GALLERY_MINE_UP  24        // nav.c CHAT_TAIL_UP
#define GALLERY_MINE_IW  (GALLERY_MINE + MEDIA_BUBBLE_TAIL)
#define GALLERY_MINE_KEEP 2        // with their pixels at once (163 KB each): no more fit the glass
void gallery_talk_mine(uint32_t id, const uint16_t *px, int side);
struct _lv_obj_t *gallery_talk_bubble(struct _lv_obj_t *row, uint32_t id, int r);   // in your row, first in it
void gallery_talk_mine_room(void);                 // Messages hid: the pixels go (read again when it's back on the glass)
void gallery_talk_give(void);                      // any task: a call is short of memory: these pixels go, the one made ahead too
void gallery_talk_look(void);                      // draw_tick, no lock: a bubble in view without its pixels gets them
void gallery_talk_mine_load(uint32_t id);          // the draw task (draw.h draw_load_mine): its picture off the card, sharp

// "gtalk <rounds>" (1-5; 0: just the sample drawings alone in the Gallery for a minute and a half): the whole thing with no mic, no sound, no OpenAI and no mail, still and moving (its own task)
bool gallery_talk_practice(int rounds);
