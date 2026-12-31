// The place card in Messages (22 Dec): what it is, and its JSON, in place_logic.h.
//
// nav.c makes it for a card JSON with "place":1 (chat_card_create: an answer's card, kept with the answer in the history
// as the weather card is). Its map is the Mac's when it drew one (GET /place/map). When it didn't, the card is words only and Puffs
// asks Mapbox itself, as for the calendar card (mapbox.c), once the talk is over; the strip comes with the map, while nothing moves.
// This file's own task (PSRAM stack) decodes it straight into the strip's two parts: one decoded map at a time,
// for the card on screen (a look every LOOK_MS while Messages is open), given back when Messages hides or the player covers it. A tap
// opens the full-screen map through the camera player (cam_alert_picture, as a drawing), its name and address in the pill; a tap or a
// swipe down closes it.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

// display lock held. NULL: not a place card. radius: a text bubble's (nav.c s_bubble_r)
lv_obj_t *place_card_create(lv_obj_t *parent, const char *json, int radius);
lv_obj_t *event_card_create(lv_obj_t *parent, const char *json);   // the calendar card (event_logic.h); its map the same way. NULL: not one
extern const lv_image_dsc_t place_mapbox_logo;   // on every map of Mapbox's (their terms), never scaled: cam_alert.c for the full screen
void place_map_ready(const char *id);   // display lock held: Now shows this event: its map is decoded before its card is made
void place_cards_release(void);   // display lock held: Messages hid, or the player covers it; the decoded map goes
