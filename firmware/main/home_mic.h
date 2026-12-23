// home_mic.h: the buttons on home (owner, 19 Dec 11:28-11:30 AM, options A and C: "if you just pick up
// the device for the first time, you have no idea how to actually interact with it"). On every home:
// Voice strip's clock face, the Classic Pals home and the Watch home. The mic is a talk-button press;
// since 12:43 PM a Sonos button mirrors it at the lower left, and both are the Apps drawer's round tiles (home_tiles.h, 1:11 PM).
#pragma once

// Where they sit: one place to change, shared with the record screen. The mic sits exactly where the
// record screen's blue send arrow is, at its size (that button 15% larger: 58 px), so a tap turns the
// mic into the arrow in the same spot (owner, 12:52 PM); the Sonos button mirrors it across the centre
// line. Both ~8 px inside the round edge (12:43 PM: "closer to the edge").
#define HOME_BTN_D    62   // 58 -> 62 (owner, 19 Dec 3:57 PM: "slightly larger"); Messages' mic and send too
#define HOME_MIC_CX   380
#define HOME_MIC_CY   362
#define HOME_MUSIC_CX (466 - HOME_MIC_CX)
#define HOME_MUSIC_CY HOME_MIC_CY

void home_mic_talk_pressed(void);   // main task: a talk press; the music icon goes this frame
void home_mic_tick(void);
void home_mic_hide_now(void);   // display lock held: an app or a sheet is coming up (nav.c), gone this frame   // ~10x a second, display lock held (watch_tick): built once, shown or hidden
