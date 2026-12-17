// Silent's bell (16 Dec 6:17 PM): the timing of the one-shot ring, pure so the host tests check it
// and tools/make_bell_icon.py draws the same frames. Silent on: the bell swings (a decaying
// 160 ms wobble about its top, the clapper lagging), then the slash draws in from top-left to
// bottom-right. Silent off: the same swing while the slash wipes away in the first 140 ms.
#pragma once
#include <stdbool.h>

#define BELL_FRAME_MS    40
#define BELL_ON_FRAMES   12    // t = 0, 40 .. 440 ms; the last is the resting bell with its slash
#define BELL_OFF_FRAMES  9     // t = 0 .. 320 ms; the last is the plain bell
#define BELL_SWING_MS    320
#define BELL_SWING_DEG   18.0f
#define BELL_DECAY_MS    110.0f
#define BELL_PERIOD_MS   160.0f
#define BELL_CLAPPER_LAG 0.22f
#define BELL_SLASH_IN0   300   // on: the slash draws in over 300..440 ms
#define BELL_SLASH_IN1   440
#define BELL_SLASH_OUT1  140   // off: it wipes away over 0..140 ms

float bell_angle_deg(int t_ms);          // the bell's swing; 0 from BELL_SWING_MS on
float bell_clapper_deg(int t_ms);        // the clapper's: (1 - lag) x the bell's
float bell_slash(bool on, int t_ms);     // how much of the slash shows, 0..1
int bell_frames(bool on);
int bell_frame_ms(int i);                // when frame i shows
