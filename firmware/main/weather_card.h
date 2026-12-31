#pragma once
#include "lvgl.h"

// The weather card for the chat, from the Mac's JSON (see weather_card.c): a message bubble MEDIA_BUBBLE_W wide with
// corners of radius (a text bubble's, nav.c s_bubble_r). Returns NULL when the JSON can't be read.
lv_obj_t *weather_card_create(lv_obj_t *parent, const char *json, int radius);
#define WEATHER_CARD_TINT   0x1C1C1E   // frosted: the voice strip's old smoky glass (clear glass since 27 Dec)
#define WEATHER_CARD_TINT_A 165        // ~65%: white words 8:1 or more over Messages' gradient
lv_obj_t *weather_icon_white(lv_obj_t *parent, const char *kind);   // 36 px, white; NULL: no memory
void weather_icon_ready(const char *kind);   // its picture, made ahead of it
