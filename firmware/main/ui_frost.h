// ui_frost.h: clear glass, as iOS (19 Dec; the clear look approved 27 Dec): what is under it shows through
// blurred and tinted, a thin white rim brighter along the top, a white glyph.
// One library for every glass button (the home mic and Sonos, Messages' mic) and the talking bar.
//
// Speed (27 Dec): what's under each shape is kept at half size as LVGL draws it, strip by strip (ui_frost_logic.c,
// host-tested); the blur runs on that copy (a quarter of the pixels) only when it changed, at most once a frame and
// once in 60 ms, so the waveform's own frames over a still face cost the stretch and the rim alone. A strip drawn before the rest
// of the shape changed uses the last blur; a short timer draws the shape once more when it stops changing. Never
// on a still screen. One shared PSRAM area (a bar and three buttons, ~64 KB), made at the first glass draw.
// Over a playing face (27 Dec): a blur at most every 250 ms, no settle redraw while frames come, and a button's inside
// a row copy of its full-size glass (~41 KB more PSRAM for three buttons). The bar too (~60 KB); its waveform's own
// refreshes there draw only the band, from that copy (voicechat.c, ui_frost_covers). The rims baked into those copies once per blur, and face frames leave the
// bar's middle out: its glass is refreshed on its own every 250 ms while a face plays (ui_frost.c, part 2).
#pragma once
#include "lvgl.h"
#include <stdint.h>

typedef struct {
    uint32_t tint;       // the glass's colour (RGB)
    uint8_t tint_a;      // how much of it over the blurred background (0..255)
    uint8_t blur;        // box radius in px, two passes (0: a flat tint, no blur)
    uint8_t rim_opa;     // the 1.5 px white rim
    uint8_t rim_top_opa; // the rim along the top edge
} ui_frost_look_t;

// The clear glass (mockup, 27 Dec): blur 14 px, RGB(120,120,130) at 40%, rim 16%, its top 38%
extern const ui_frost_look_t ui_frost_clear;

// The biggest shapes the shared area holds: one bar and three buttons
#define UI_FROST_MAX_W 364
#define UI_FROST_MAX_H 84

// A d x d round glass button on parent, centred on cx,cy, with glyph (A8, drawn white) in the middle.
// d at most UI_FROST_MAX_H. Hidden until shown; clickable.
lv_obj_t *ui_frost_button(lv_obj_t *parent, int d, int cx, int cy, const lv_image_dsc_t *glyph, const ui_frost_look_t *look);
// A w x h glass bar with fully round ends at x,y (at most UI_FROST_MAX_W x UI_FROST_MAX_H). Not clickable.
lv_obj_t *ui_frost_bar(lv_obj_t *parent, int x, int y, int w, int h, const ui_frost_look_t *look);
// Only the bar's right-hand show_w px are glass (its width while it widens from the right end; w: all of it)
void ui_frost_bar_show(lv_obj_t *bar, int show_w);
void ui_frost_release(void);   // the shared area back (Classic); made again at the next glass draw
void ui_frost_drop_copies(void);   // display lock held: the bar's full-size copy (~61 KB) back now (an install, the face short of room)
void ui_frost_freeze_blur(bool on);   // nav_show "talkbar blur 0/1": every glass keeps its last blur / blurs again
// Messages moving (nav.c, each sheet step and list scroll step; LVGL task): every glass keeps its last blur and takes no
// capture; 120 ms after the last call it ends and each shown glass is drawn, captured and blurred once more
void ui_frost_motion(void);
bool ui_frost_moving(void);
// this glass over something that moves all the time (a Gallery drawing playing): on, it blurs what's under it afresh once,
// whole, and keeps that (no capture and no blur a frame) till it is asked again or off
void ui_frost_once(lv_obj_t *o, bool on);
uint32_t ui_frost_blurs(void);   // blurs so far (nav.c's "glass reused" per Messages motion)
// sprites.c, display lock held: the bar's middle (screen coords) when it's up and hides what's under it whole; a face
// frame then leaves it out, and the bar's glass gets its own refresh while frames come (27 Dec, talkbar TE)
bool ui_frost_face_hole(lv_area_t *out);
// LVGL task, in a refresh: true when this refresh only touches the inside of the bar while a face plays (the waveform's
// own, 27 Dec evening: no capture, no blur) and the bar's stored glass is drawn whole over every pixel of area (screen
// coords). What's under area needn't be drawn (voicechat's band cover answers LV_EVENT_COVER_CHECK with it).
bool ui_frost_covers(const lv_area_t *area);
uint32_t ui_frost_quiet_refreshes(void);   // such refreshes so far (the "talk: wave" line)
// Pressed: a white disc with a dark glyph while the finger is on it (owner 20 Dec 6:57 PM), for both mics.
void ui_frost_press_white(lv_obj_t *button);
