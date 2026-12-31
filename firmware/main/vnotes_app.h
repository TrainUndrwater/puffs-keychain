// vnotes_app.h: the voice notes app
// A sheet like every app: the saved notes as cards (ui_card, as Alerts and Sonos), one
// note's page, and the recording screen. A pull down while it records goes home and it keeps recording, with a red pill at
// the top of every screen that brings it back. A long recording's screen goes dark after DIM_MS; a touch lights it.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

// All of these: the display lock held
void vnapp_build(lv_obj_t *panel);       // once, on first open
void vnapp_freed(void);   // closed and its panel deleted: what pointed into it is forgotten (nav.c apps_free)
bool vnapp_busy(void);                   // a recording needs its screen: not freed
void vnapp_shown(void);                  // every open: recording, its screen; else the list
void vnapp_hidden(void);                 // closed: playing stops, the open note's words go back to PSRAM
void vnapp_tick(void);                   // nav's tick: what the recorder and the Mac did since
// one note as a card, w wide, that follows the note's state while it's up (Messages: the note you asked for there)
lv_obj_t *vnapp_card(lv_obj_t *parent, const char *id, int w);

// From any task
void vnotes_app_button(void);   // the talk button while a note records: its screen comes back; already there, the note stops
void vnotes_app_ask(void);      // asked for in chat: the answer is heard out, then the recording screen slides up
bool vnotes_app_dim(void);      // the rest button while a note records: dark, still recording. false: nothing records
