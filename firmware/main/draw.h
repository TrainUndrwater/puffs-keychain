// "Draw a ___" (21 Dec; draw_logic.h): a card in Messages with the plain loading ring,
// then the picture in the camera card's layout; a tap opens it full screen through the camera player. Puffs asks
// OpenAI itself with the kept key (live_kit.h), Mac or no Mac. One drawing at a time, in its own task (PSRAM stack).
//
// Who starts one:
//   - a GPT call: its draw(subject) function tool (live.c, on "oai-events" in a call Puffs started itself; an 'L'
//     frame's "draw" from the Mac in a call through it)
//   - the Mac's Claude in an ask: an 'R' frame {"draw": "<subject>"} (talk.c)
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "sdkconfig.h"

#if CONFIG_PUFFS_LIVE_VOICE
bool draw_start(const char *subject);   // any task. false: nothing to draw, or one is being drawn now
// ...animated (a looping GIF made into frames) when asked, or when the subject asks for motion (draw_anim_intent)
bool draw_start_anim(const char *subject, bool animated);
// ...a change to the drawing this talk began over, or to the one it became (gallery.h gallery_call_drawing): the picture
// itself is sent and changed (draw_logic.h draw_edit_head). change empty, or no such drawing: as draw_start_anim
bool draw_start_change(const char *subject, bool animated, const char *change);
bool draw_practice(bool on);            // the practice's sample drawings made and the real ones put aside; off: as it was
bool draw_test_change(void);            // the silent practice (gallery_talk.c): the same path, no request, nothing kept
bool draw_load_mine(uint32_t gid);      // the main loop: gallery_talk_mine_load(gid) in the draw task; false: it's at work
void draw_open_gallery(uint32_t gid);   // any task: a Gallery drawing full screen, as a tap on any picture in Messages
// the screen test: an animated drawing whose GIF comes from the Mac (a sample left there), never from OpenAI
bool draw_test_gif(const char *subject);
const char *draw_reply(void);           // what the voice is told about the last draw call (draw_reply_text)
bool draw_busy(void);                   // a drawing is on its way: the screen and Wi-Fi stay up (main.c), a call's quiet minute waits
bool draw_saving(void);                 // its file is coming in and being saved now (the talk's gaps say so)
void draw_tick(void);                   // the main loop: the cards, their pictures, the task
void draw_card_tap(const char *id);     // nav.c (LVGL): a drawing's card was tapped
bool draw_card_reloads(const char *id); // its picture can be read again (the SD card, or the one copy held without a card)
void draw_card_reveal(const char *id);  // nav.c (LVGL): a new drawing's big reveal, full screen as a tap, closing by itself
#else
static inline bool draw_start(const char *subject) { (void)subject; return false; }
static inline bool draw_start_anim(const char *subject, bool animated) { (void)subject; (void)animated; return false; }
static inline bool draw_start_change(const char *subject, bool animated, const char *change) { (void)subject; (void)animated; (void)change; return false; }
static inline bool draw_practice(bool on) { (void)on; return false; }
static inline bool draw_test_change(void) { return false; }
static inline bool draw_load_mine(uint32_t gid) { (void)gid; return false; }
static inline void draw_open_gallery(uint32_t gid) { (void)gid; }
static inline bool draw_test_gif(const char *subject) { (void)subject; return false; }
static inline bool draw_busy(void) { return false; }
static inline bool draw_saving(void) { return false; }
static inline const char *draw_reply(void) { return ""; }
static inline void draw_tick(void) {}
static inline void draw_card_tap(const char *id) { (void)id; }
static inline bool draw_card_reloads(const char *id) { (void)id; return true; }
static inline void draw_card_reveal(const char *id) { (void)id; }
#endif
