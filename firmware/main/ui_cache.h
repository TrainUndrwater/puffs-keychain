#pragma once
// Draw once, then move the picture: each row (direct child) of a list is drawn into a picture
// once its content has settled, and the picture is drawn while nothing in the row changes.
// Self-checking every frame (ui_cache.c); nothing needs to tell it about changes.
#include "lvgl.h"

void ui_cache_list(lv_obj_t *list);
void ui_cache_enable(bool on);   // off: every picture is dropped and rows draw themselves (measurement, before/after pictures)
void ui_cache_only(lv_obj_t *list, bool on);   // this list alone, in a build with them off (display lock held)
void ui_cache_stats(uint32_t *rows, uint32_t *kb, uint32_t *made, uint32_t *dropped, uint32_t *refused, uint32_t *make_ms);
