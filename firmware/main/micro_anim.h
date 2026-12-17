// One-shot micro-animations (person, 17 Dec: picks #2, #3, #4, #5 and #10 from the mockup
// firmware/mockups/micro-animations): their timing, pure so the host tests check it
// (tests/host/test_micro_anim.py). Every curve plays once on its event and ends at rest:
// nothing here runs while the screen is still.
//   #2  Added!          a green circle pops in, a white tick draws, 8 confetti bits burst and fall
//   #3  Nope shake      the failed bubble shakes side to side 4 times, decaying
//   #4  Bolt pop        the charge bolt scales in with overshoot, one ring ripples out
//   #5  Squishy toggle  a Settings switch's knob stretches mid-travel, overshoots and settles
//   #10 Arc unfurls     the listening arc grows out from 12 o'clock, and pulls back in
#pragma once
#include <stdbool.h>

// ---- #2 Added!
#define MA_ADDED_D         84      // circle, px
#define MA_ADDED_POP_MS    280     // pop in, with overshoot
#define MA_ADDED_PEAK      1.12f
#define MA_TICK_T0         140     // the tick starts drawing
#define MA_TICK_MS         220
#define MA_CONFETTI_N      8
#define MA_CONFETTI_MS     650     // burst, fall and fade
#define MA_ADDED_HOLD_MS   1150    // the circle stays until here, then fades
#define MA_ADDED_FADE_MS   200
#define MA_ADDED_TOTAL_MS  (MA_ADDED_HOLD_MS + MA_ADDED_FADE_MS)
float ma_added_scale(int t_ms);                 // circle size, 0 .. peak .. 1
float ma_added_opa(int t_ms);                   // circle and tick, 1 then fading to 0
float ma_tick(int t_ms);                        // how much of the tick shows, 0..1
// confetti bit i at t: offset from the circle's centre (px, y down), its opacity 0..1
void ma_confetti(int i, int t_ms, float *dx, float *dy, float *opa);

// ---- #3 Nope shake
#define MA_SHAKE_MS        480
#define MA_SHAKE_AMP       16.0f
#define MA_SHAKE_CYCLES    4
float ma_shake_x(int t_ms);                     // translate_x, px; 0 at both ends

// ---- #4 Bolt pop
#define MA_BOLT_MS         300
#define MA_BOLT_PEAK       1.3f
#define MA_RING_MS         380
#define MA_RING_GROW       2.6f                // the ring's diameter, in bolt heights, at the end
float ma_bolt_scale(int t_ms);                  // 0 -> 1.3 -> 1
float ma_ring(int t_ms, float *opa);            // diameter factor 1 .. MA_RING_GROW, opacity 1 -> 0

// ---- #5 Squishy toggle
#define MA_SQUISH_SLIDE_MS 300
#define MA_SQUISH_SETTLE_MS 150
#define MA_SQUISH_MS       (MA_SQUISH_SLIDE_MS + MA_SQUISH_SETTLE_MS)
#define MA_SQUISH_STRETCH  0.45f               // up to 1.45x the knob's width, mid-travel
#define MA_SQUISH_OVER_PX  7.0f
// the knob's travel 0..1 (more than 1 while it overshoots), for a track of travel_px
float ma_squish_pos(int t_ms, float travel_px);
float ma_squish_w(int t_ms);                    // knob width factor, 1 .. 1.45 .. 1

// ---- #10 Arc unfurls
#define MA_UNFURL_MS       260
#define MA_RETRACT_MS      200
#define MA_UNFURL_BACK     1.3f                // ease-out-back constant: ~6% overshoot
float ma_unfurl(int t_ms);                      // the arc's span 0 -> ~1.06 -> 1
float ma_retract(int t_ms);                     // 1 -> 0, easing in
