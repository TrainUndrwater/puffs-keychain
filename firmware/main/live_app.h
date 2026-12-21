// The Live app (owner, 21 Dec 2026): opening it starts a call with GPT-Live, leaving it hangs up.
#pragma once
#include "lvgl.h"

void liveapp_build(lv_obj_t *panel);   // once, on first open (display lock held)
void liveapp_shown(void);              // every open: starts the call
void liveapp_hidden(void);             // closed: ends it
// the GPT voices, shared with Settings > Voice (saved on Puffs)
int live_voice_count(void);
const char *live_voice_name(int i);
int live_voice_get(void);
void live_voice_set(int i);
const char *live_voice_id(void);
