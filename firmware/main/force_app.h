// force_app.h: Force, a test app (29 Dec). force_app.c says how
#pragma once
#include "lvgl.h"
void forceapp_build(lv_obj_t *panel);   // once, on first open (display lock held)
void forceapp_shown(void);              // every open
void forceapp_hidden(void);             // closed
