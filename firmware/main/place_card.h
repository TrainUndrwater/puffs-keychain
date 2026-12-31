// The place card in Messages (owner, 22 Dec 1:12 PM "Build a maps card"): what it is, and its JSON, in place_logic.h.
//
// nav.c makes it for a card JSON with "place":1 (chat_card_create: an answer's card, kept with the answer in the history
// as the weather card is). Its map, when the Mac drew one, comes from the bridge (GET /place/map) in this file's own task
// (PSRAM stack), decoded straight into the strip's two parts: one decoded map at a time, for the card on screen (a look
// every PLACE_LOOK_MS while Messages is open), given back when Messages hides or the player covers it. A tap opens the
// full-screen map through the camera player (cam_alert_picture, as a drawing), its name and address in the pill; a tap
// or a swipe down closes it. Mac off: the card has no map strip, and a tap does nothing.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

// display lock held. NULL: not a place card. radius: a text bubble's (nav.c s_bubble_r)
lv_obj_t *place_card_create(lv_obj_t *parent, const char *json, int radius);
lv_obj_t *event_card_create(lv_obj_t *parent, const char *json);   // the calendar card (event_logic.h); its map the same way. NULL: not one
void place_cards_release(void);   // display lock held: Messages hid, or the player covers it; the decoded map goes
