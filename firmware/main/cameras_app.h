// Since 18 Dec 9:40 PM (owner's card): TWO pages, Today then Settings; the camera grid (page 1
// below) is gone, its mute and Pause all now at the end of Settings.
// The Cameras app (mockup firmware/mockups/cameras-app.png, OK'd 17 Dec 10:58 PM): a drawer app
// with three pages, swiped sideways. 1 Cameras: each camera's last picture and when, long-press
// mutes it for an hour, Pause all 1 h. 2 Today: what the cameras flagged today with Claude's line
// (family sightings counted, never shown); tap replays it full screen. 3 Settings: full screen,
// hide family, deliveries only, quiet hours. All of it lives on the Mac (GET /camera/app);
// pictures are fetched on open and given back when the app closes. No sound, no buzz.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

void camapp_build(lv_obj_t *panel);   // once, on first open (display lock held)
void camapp_shown(void);              // every open: page 1, fresh from the Mac
void camapp_hidden(void);             // closed: the pictures go back to PSRAM (display lock held)
