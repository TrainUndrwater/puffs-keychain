// Voice chat (beta), v2: the playground's home face while the beta is on (owner 19 Dec 10:37 AM:
// "the WHOLE mocked-up experience"): a big clock, the pal smaller under it with its own idle
// animation. Talk, swipes, the drawer and alerts work as on the Pals home (the face is a picture on
// home, under all of them, and never takes a touch). No blur or unread dot: every answer comes in
// Messages (owner, 19 Dec 12:57 PM).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "home_picker_logic.h"

// Layout (owner photo, 19 Dec 11:21 AM: "the Puffs avatar needs to be larger and lower ... the time is
// cut off at the bottom ... needs to be larger and move it up"): a 180 px Oswald clock (digits ~147 px)
// on a baseline at y 205, the pal ~340 px wide from y 190 running off the bottom like the Pals home bust,
// (12:43-12:47 PM: the clock behind the pal in a grey gradient, the pal up to y 165; the alerts are in
// the status pill at the top of every screen, ui_status.c).
#define VCF_CLOCK_PCT  90   // the clock's size, of the font's 180 px (owner 3:35 PM, B: 10% shorter, nudged up)
#define VCF_CLOCK_BASE 187  // the clock's baseline (1:13 PM 205 -> 195; 3:35 PM 8 more)
#define VCF_PAL_CX    233   // the pal's centre line
#define VCF_PAL_TOP   145   // the top of the pal itself (not its frame): up into the clock's foot (12:43 PM); 3:35 PM B: 20 px up, over the bottom third
#define VCF_SCENE_W   300   // a scene face's width on the home face (owner 11:01 AM: "lower and smaller")
#define VCF_SCENE_BOTTOM 464   // a scene face's foot: on the screen's bottom edge (owner 11:57 AM: "the faded edge at the bottom ... aligned with the bottom of the screen")
#define VCF_PAL_W     340   // the pal's own width on the face (its native size if that's within 15%)

void vcface_tick(int64_t now, bool on, bool recording);   // lock held: built, shown; recording: the record
                                                          // screen is over home. Logs each return to home and
                                                          // puts a missing clock back (once a second at most)        // lock held: built, shown
bool vcface_bounce(void);
void vcface_release(void);   // lock held: Classic: the face and its clock's memory go (built again when UI v2 is on)   // lock held: the face's pal does the tap bounce; false if no face shows
void vcface_bake(const uint16_t *still, int w, int h);   // once per pal: the clock's tint from its still
// lock held: once per face (and when its profile changes): its place, from its art's box in its frame (x0, y0, x1, y1)
// and its profile line (voicechat_logic.h vc_place; NULL: automatic)
void vcface_place(const char *face, int w, int h, const int box[4], const char *profile);
const char *vcface_placed(void);   // the face the place is for ("" none)
void vcface_forget(void);          // any task: placed again at the next bake
// A face's look on home before it's there (home_picker.c, 29 Dec): the same numbers vcface_place and vcface_bake come to
typedef struct { char face[40]; int w, h, cx, y0, scale, top, dx; uint32_t clock_top, clock_bot; bool over; } vcf_look_t;   // over: a drawing, the clock on top
void vcface_drawing_look(vcf_look_t *l, const char *name);   // any task: a drawing's (home_drawing.h), always the same: it fills home
bool vcface_look(vcf_look_t *l, const char *face, int w, int h, const int box[4], const char *profile, const uint16_t *still);   // any task
bool vcface_look_now(vcf_look_t *l);          // lock held: home's own (false: none placed yet)
void vcface_set_look(const vcf_look_t *l);    // lock held: a face just chosen, before its first frame shows
void vcface_clock(hp_clock_t *c, const vcf_look_t *l);   // lock held: home's clock now, in that face's grey (a NULL: no time)
lv_obj_t *vcface_obj(void);                  // the face and its clock, 466 x 466, under everything else on home (NULL: not built)
void vcface_rest(lv_obj_t *cover);           // lock held: home's clock alone on the rest cover, where home has it (NULL: gone)
bool vcface_rest_late(void);                 // any task: the minute has changed under the rest clock (LVGL's timers stand still in light sleep)
void vcface_rest_turn(void);                 // lock held: it is made again at LVGL's next turn
bool vcface_rest_drawn(void);                // lock held: it's been drawn since
bool vcface_clock_ready(void);               // lock held: there's a time to show at rest
int vcface_clock_gen(void);                   // another number each time the clock's picture is made
const lv_image_dsc_t *vcface_frame(void);     // lock held: the frame home's face shows (NULL: none)
void vcface_blank(bool on);                   // lock held: no face on home while its buffers still hold another's frame
