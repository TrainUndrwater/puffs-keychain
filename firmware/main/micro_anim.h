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

// ---- Action animations (person, 17 Dec: picks 1, 2 and 9 from the action-animations mockup).
// Everything stays inside the button (or the to-do's row); the action itself fires at once.
//   1  Yes press   a green answer button squishes, its word fades, a white tick draws, it bounces back
//   2  No press    a red one squishes, its word fades, a white X draws in two strokes, a small shake-off
//   9  To-do done  the to-do's checkbox fills green with the tick, a line crosses out its text, it greys
#define MA_PRESS_SQUISH    0.92f
#define MA_PRESS_IN_MS     90      // squish in
#define MA_PRESS_FADE_MS   120     // the word fades out
#define MA_MARK_T0         120     // the tick / X starts drawing
#define MA_MARK_MS         220
#define MA_YES_MS          400     // bounce back past full size (~3%) and settle
#define MA_YES_PEAK        1.03f
#define MA_NO_BACK_MS      80      // back to full size, then the shake-off
#define MA_NO_SHAKE_MS     360
#define MA_NO_SHAKE_AMP    7.0f
#define MA_NO_MS           (MA_PRESS_IN_MS + MA_NO_BACK_MS + MA_NO_SHAKE_MS)
float ma_press_scale(int t_ms, bool yes);       // 1 -> 0.92 -> (yes: 1.03 ->) 1
float ma_press_word(int t_ms);                  // the word's opacity, 1 -> 0
float ma_mark(int t_ms);                        // how much of the tick / X shows, 0..1
float ma_no_x(int t_ms);                        // the shake-off, px; 0 at rest

#define MA_TODO_BOX_MS     200     // the checkbox fills (a small pop)
#define MA_TODO_TICK_T0    100
#define MA_TODO_TICK_MS    200
#define MA_TODO_LINE_T0    150     // the line across the text
#define MA_TODO_LINE_MS    300
#define MA_TODO_MS         (MA_TODO_LINE_T0 + MA_TODO_LINE_MS)
float ma_todo_box(int t_ms);                    // the green fill's size, 0 -> 1.1 -> 1
float ma_todo_tick(int t_ms);                   // 0..1
float ma_todo_line(int t_ms);                   // 0..1, and the text's grey with it

// Two buttons carry their own small icon (person, 17 Dec: cells E and G of the button-icons
// mockup); on a tap it plays in place of the generic tick / X, and the word stays.
//   E  Draft reply  an envelope left of the word: its flap folds shut, a tiny tick seal pops on its corner
//   G  Snooze       an alarm clock left of the word: it rattles (4 wobbles, ~18 deg, decaying) with a
//                   little hop, and one small "z" drifts up and fades
#define MA_FLAP_T0         60
#define MA_FLAP_MS         260
#define MA_SEAL_T0         300
#define MA_SEAL_MS         220
#define MA_ENVELOPE_MS     (MA_SEAL_T0 + MA_SEAL_MS)
#define MA_RATTLE_T0       MA_PRESS_IN_MS
#define MA_RATTLE_MS       460
#define MA_RATTLE_DEG      18.0f
#define MA_HOP_PX          4.0f
#define MA_Z_T0            150
#define MA_Z_MS            400
#define MA_Z_RISE          14.0f
#define MA_CLOCK_MS        (MA_RATTLE_T0 + MA_RATTLE_MS)
float ma_flap(int t_ms);                        // 0 open .. 1 shut
float ma_seal(int t_ms);                        // the seal's size, 0 -> 1.15 -> 1
float ma_rattle_deg(int t_ms);                  // the clock's tilt, degrees; 0 at rest
float ma_hop(int t_ms);                         // the clock's lift, px (up is negative); 0 at rest
void ma_z(int t_ms, float *rise, float *opa);   // the "z": px above its start, opacity
