// hw_volume: the one library for volume on the up/down buttons (owner, 21 Dec 2:13 PM "Volume in Messages, any
// mode", and 7:01 PM: "a standard up and down button library ... on the voice page and on the messages tab").
// On a screen that opts in (hw_volume_here: Messages with its on-screen mic, and Settings > Sound & voice > Voice),
// a short press of the top button is one step louder and the bottom button one step quieter, held a step every
// 250 ms. That is the device's own volume: Settings > Sound & voice > Volume's level (audio_set_volume, NVS "vol",
// 10 % floor), applied to the speaker at once (audio_volume_apply), saved when the press ends, with a light tick
// (none at night or in Silent) and a slim bar at the right edge for 1.2 s; Settings' Volume row follows it. Every
// other screen keeps the buttons as they were (top talks, bottom rests), and the power chip's long press on the top
// button still powers off. The decisions are in hw_volume_logic.c (host-tested).
#pragma once
#include <stdbool.h>
#include "hw_volume_logic.h"

bool hw_volume_here(void);   // any task: Messages is on top with its mic, so the buttons are volume (read as a press begins)
void hw_volume_event(int arg, bool woke_screen);   // main task: EV_HW_VOL (HWVOL_EV_*); woke_screen: the press only woke it

// nav.c (the one hook there): Messages is the top sheet, nothing over it; and Settings' Volume row follows a change
bool nav_chat_on_top(void);
bool nav_voice_page_on_top(void);   // Settings is open at Sound & voice > Voice, nothing over it
void nav_volume_changed(void);   // display lock held
bool nav_music_on_top(void);     // Music is up, nothing over it: the buttons step the Sonos volume (music_hw_volume)
