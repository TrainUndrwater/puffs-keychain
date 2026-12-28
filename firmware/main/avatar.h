// The on-screen critter ("Puffs"), drawn with LVGL shapes.
//
// Milestone 1 draws the whole critter from circles and pills so it runs
// with no image assets. The hi-fi plan (pre-rendered fuzzy body sprites
// with LVGL-drawn eyes, mouth and effects on top) swaps in later through
// avatar_set_body_image() without touching the state logic.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "lvgl.h"
#include "app.h"

void avatar_init(void);                    // builds the screen
void avatar_set_mood(mood_t mood);
void avatar_vcface(bool on);         // Voice chat (beta)'s home face is over the pal
lv_obj_t *avatar_sprite_obj(void);   // the pal's picture on home (Voice chat beta's face goes over it)
void avatar_cover(bool covered);   // a panel covers home: hide the fox
void avatar_face(bool on);         // the Watch home screen is up over the pal: hide it, hold its frames
void avatar_put_above_pal(lv_obj_t *o);   // o (a child of home) just over the pal, under its effects
void avatar_rest(int stage);       // battery rest, display lock held: 0 normal, 1 only the z's, 2 only the green dot, 3 all black (overnight)
int avatar_rest_stage(void);
// The pal's current frame, blurred and darkened, as a side x side RGB565
// picture of the whole screen (the chat's backdrop). False when there is no
// pal frame on screen to take.
bool avatar_pal_blur(uint16_t *dst, int side);
// The pal's own colours as it stands now, at pct% brightness: the top-left and top-right
// quarters of its frame and the bottom half (0xRRGGBB each). false: no pal picture to read
bool avatar_pal_colours(uint32_t *top_left, uint32_t *top_right, uint32_t *bottom, int pct);
bool avatar_pal_blur_keep(uint16_t *dst, int side, int keep);   // keep: light left, of 256
void avatar_set_status(const char *text);  // a dark capsule near the bottom (title, grey line); NULL hides it
void avatar_set_status_quiet(const char *text);   // the same, without the click (Weak Wi-Fi: no buzz, 26 Dec)
void avatar_status_split(const char *text, char *title, size_t tn, char *sub, size_t sn);   // the capsule's two lines
void avatar_tick(void);                    // call ~10x per second (timer, level ring, voice bars)
// Quick ask on home, after BOOT is let go: the chat's typing bubble in Puffs' place
// and your words in blue above it, in the chat's column. heard may be NULL or empty.
void avatar_talk_wait(const char *heard);
void avatar_talk_heard(const char *heard); // the Mac's transcript replaces the rough caption
void avatar_talk_reply(const char *text); // the answer, on home (replies not in chat), all at once if no word timings
void avatar_talk_say(const char *sentence, int ms);   // a spoken sentence: its words appear over ms, on home
void avatar_reply_reset(void);             // a new ask: forget the last answer
bool avatar_reply_busy(void);              // words still to appear
void avatar_reply_flush(void);
void avatar_talk_fly_away(void);
// The Watching badge (shown or not): the battery % and the badge make one row,
// centred at the top of home (iOS redesign 01); avatar.c places both.
void avatar_badge_beside(lv_obj_t *badge, bool shown);
void avatar_set_incognito(bool on);         // the small hat-and-glasses beside the battery           // swipe up: the bubbles fly off the top, then clear
void avatar_set_battery(int percent, bool charging);   // the small number at the top of home             // show every word now (voice interrupted)
void avatar_talk_clear(void);              // the reply arrived (the chat slides down), or it failed
void avatar_set_body_image(const lv_image_dsc_t *img);  // hi-fi body, later
// The screen entered or left its 8-color low-power mode (dozing).
void avatar_set_low_color(bool on);
// A tap on the pal: a squash bounce.
void avatar_tap(int x, int y, bool on_pal);   // a tap on the pal bounces it
// Always-on recording indicator: a thin green ring on the very edge of the
// screen and "Always-on recording" at the top, on every screen.
void avatar_set_always_on(bool on);

// one-shot micro-animations (person, 17 Dec): the charge bolt's pop on USB in, the status line's shake
void avatar_bolt_pop(void);
void avatar_shake_status(void);
