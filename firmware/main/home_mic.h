// home_mic.h: the buttons on home (owner, 19 Dec 11:28-11:30 AM, options A and C: "if you just pick up
// the device for the first time, you have no idea how to actually interact with it"). On every home:
// Voice strip's clock face, the Classic Pals home and the Watch home. The mic is a talk-button press;
// a Sonos button mirrors it at the lower left; both are clear glass (ui_frost), Sonos its gradient tile while it plays (home_tiles.h).
#pragma once

// Where they sit: one place to change, shared with the talking bar and Messages' mic. Two clear glass circles
// (27 Dec: the approved clear-glass design), 84 px, 6 px inside the round rim, the Sonos button
// mirroring the mic across the centre line; while you talk one glass bar joins them (voicechat.c): its round
// ends are exactly these two circles.
#define HOME_BTN_D    84   // 62 -> 84 (27 Dec); 58 -> 62 (19 Dec: a bit larger)
#define HOME_MIC_CX   373
#define HOME_MIC_CY   354
#define HOME_MUSIC_CX (466 - HOME_MIC_CX)
#define HOME_MUSIC_CY HOME_MIC_CY

void home_mic_talk_pressed(void);   // main task: a talk press; the music icon goes this frame
void home_mic_tick(void);
void home_mic_hide_now(void);   // display lock held: an app or a sheet is coming up (nav.c), gone this frame   // ~10x a second, display lock held (watch_tick): built once, shown or hidden
