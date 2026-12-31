// Voice chat (beta): a second way to talk to Puffs, Settings > Appearance > Voice chat: Classic
// (today's, the default, unchanged) or Voice strip (beta). Spec: voice-strip-kit/build-spec.md
// (owner approved 19 Dec 10:05 AM: "a new experimental user experience within settings ... a new
// toggle"); the look and motion are the playground "Puffs voice message playground".
//
// In Voice strip mode:
//   Record   one clear glass bar over home's face or Messages (27 Dec), a scrolling strip of pills drawing
//            your voice in it, newest on the right, and an orange Stop in its right end.
//   Send     the talk button, the arrow, or the usual pause: the pal shrinks to the bottom and the
//            strip folds into a blue bubble, your newest message in Messages; it turns into your
//            words when the Mac has them.
//   Reply    as today (typing dots, the white bubble); a mic button at the bottom left of Messages
//            records again. Every answer comes here, in Messages (owner, 19 Dec 12:57 PM: no long
//            jobs, no chip, no answer card over home).
//
// Everything lives here; Classic never makes any of it (nothing is built until the mode is on).
// Hooks elsewhere are one line each, guarded by voicechat_on().
#pragma once
#include <stdbool.h>
#include "lvgl.h"

void voicechat_init(void);            // nav_init, display lock held: reads the saved choice
bool voicechat_on(void);              // Voice strip (beta) is the chosen style
bool voicechat_face_profile(const char *pal, char *line, size_t n);   // its profile's line on the card (any task; 2 KB of stack)
int voicechat_face_start(const char *pal, int frames);   // a picked face's first frame: its profile's start=N (27 Dec)
void voicechat_set(bool on);          // Settings: saved in NVS ("chat_style"), applied at once (lock held)

// hooks (display lock held unless said)
void voicechat_take(bool on, bool sent);   // recording while an earlier question is worked on (main.c); off: was it kept?
void voicechat_set_asking(bool asking);           // avatar_set_mood: the mood is "listening for you"
void voicechat_handsfree(bool armed);             // nav_chat_handsfree (any task): Messages' mic waits for you
void voicechat_chat_attach(lv_obj_t *sheet);      // build_chat: Messages' sheet, for the mic and the pal
void voicechat_rise(void);            // the strip up over Messages ahead of the mic (Tell Puffs on a video); display lock held
bool voicechat_bar_home(void);        // the bar is up, or a call from home / "talkbar" waits for it: home's buttons away
// The tick pauses when nothing moves; this starts it again (any task; takes the lock only when paused)
bool voicechat_moving(void);          // the strip or its fold is on screen: nothing else moves under it (display lock held)
void voicechat_wave_sample(bool on);   // the screen pass: the wave bubble gets a made-up voice shape
lv_obj_t *voicechat_wave_bubble(lv_obj_t *bubble);   // nav: your voice message in your blue bubble (NULL: no memory)
bool voicechat_wave_fold(void);                      // nav: it folds out of the strip into that bubble; false: no motion
void voicechat_words_in(lv_obj_t *label);            // nav: your words replace it, fading in as the bubble grows
void voicechat_call_home(bool on);   // a call pressed on home (before voicechat_live): the bar on home till words come
int voicechat_bar_fps(void);   // the last bar's frames a second, once it has gone (0: still up)
void voicechat_demo(bool on);        // nav_show "talkbar"/"talkdemo": the bar with a made-up voice, no mic, no sound
void voicechat_demo_wave(bool on);   // nav_show "talkbar wave 0/1": the strip held still / moving again (the bar stays)
void voicechat_hang(void);      // Stop in a call: the bar and its square go now (live_chat_stop)
void voicechat_live(bool on);         // a live call in Messages (live_chat.c): the strip stays up, moving with whoever speaks
void voicechat_profiles_offer(const char *stamp);   // mac_status.c: the Mac's face profiles' stamp (new: fetched)
void voicechat_pal_files_changed(const char *pal);   // sync.c: a pal's files were swapped or moved: bake it again
void voicechat_wake(void);                        // talk_start, the pal starting to speak, a pal change

#include "home_mic.h"
// The talking bar (one glass bar on home and over Messages, 27 Dec): its height and top edge; its round ends are exactly
// the two home buttons (a video you tell Puffs about rests just above it)
#define VC_CAP_H   HOME_BTN_D
#define VC_CAP_TOP (HOME_MIC_CY - VC_CAP_H / 2)
// Messages' newest message rests this far above the bottom: clear of its 84 px mic (and the bar), the call's gap
// (27 Dec: 116 left the old 62 px mic over the last 19 px; the 84 px glass reaches up to 312)
#define VC_CHAT_PAD_BOTTOM (466 - VC_CAP_TOP + 14)
