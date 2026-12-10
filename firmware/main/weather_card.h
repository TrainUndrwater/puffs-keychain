#pragma once
#include "lvgl.h"

// The weather card for the chat, from the Mac's JSON (see weather_card.c).
// Returns NULL when the JSON can't be read.
lv_obj_t *weather_card_create(lv_obj_t *parent, const char *json);
