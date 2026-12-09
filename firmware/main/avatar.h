// The on-screen critter ("Puffs"), drawn with LVGL shapes.
//
// Milestone 1 draws the whole critter from circles and pills so it runs
// with no image assets. The hi-fi plan (pre-rendered fuzzy body sprites
// with LVGL-drawn eyes, mouth and effects on top) swaps in later through
// avatar_set_body_image() without touching the state logic.
#pragma once
#include "lvgl.h"
#include "app.h"

void avatar_init(void);                    // builds the screen
void avatar_set_mood(mood_t mood);
void avatar_cover(bool covered);   // a panel covers home: hide the fox
void avatar_set_status(const char *text);  // small text near the bottom; NULL hides it
void avatar_tick(void);                    // call ~10x per second (timer, level ring, voice bars)
// Quick ask on home, after BOOT is let go: a "One sec..." bubble by the pal
// and the words heard so far at the bottom. heard may be NULL or empty.
void avatar_talk_wait(const char *heard);
void avatar_talk_heard(const char *heard); // the Mac's transcript replaces the rough caption
void avatar_talk_reply(const char *text); // the answer, on home (replies not in chat)
void avatar_talk_clear(void);              // the reply arrived (the chat slides down), or it failed
// "rain" or "storm" shows rain, and the umbrella pose with hi-fi sprites
void avatar_set_weather(const char *kind);
// Yes/no card (MOOD_CONFIRM): the question shows at the top, with X and
// check buttons that post EV_CONFIRM. Use it before anything that leaves
// your machines or can't be undone. Nothing asks one yet.
void avatar_set_confirm_question(const char *question);
void avatar_set_body_image(const lv_image_dsc_t *img);  // hi-fi body, later
// The screen entered or left its 8-color low-power mode (dozing).
void avatar_set_low_color(bool on);
// A tap on the pal: squash bounce and a few floating hearts.
void avatar_tap(int x, int y, bool on_pal);   // a tap on home: hearts float up; on the pal it bounces too
// Always-on recording indicator: a thin green ring on the very edge of the
// screen and "Always-on recording" at the top, on every screen.
void avatar_set_always_on(bool on);
