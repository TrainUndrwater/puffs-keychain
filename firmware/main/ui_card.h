// One card for every list (owner approved the card library, 13 Dec, mockup card-library.png):
// alerts, Music Recent and Speakers. Same height, gap, radius and fill everywhere; the
// content varies. Next to ui_press (the squish) and ui_drag (the finger maths).
//
//   lv_obj_t *c = ui_card_create(list, 386);     // 108 tall, radius 26, rgba(36,36,40,.94)
//   lv_obj_t *lead = ui_card_lead(c);            // 80 px slot on the left: art or an icon
//   ui_card_set_top(c, "Mail", "Yesterday");     // optional grey line, 21 px (alerts)
//   ui_card_set_main(c, "Sam");                  // Inter Semibold 24, white, one line
//   ui_card_set_sub(c, "Are we still on?");      // Inter Regular 23, #B4B4B9, one line
//
// Tapping squishes it through ui_press (ui_press_add or ui_press_add_then on the card).
#pragma once
#include "lvgl.h"
#include <stddef.h>
#include <time.h>

#define UI_CARD_H      108
#define UI_CARD_GAP    14
#define UI_CARD_RADIUS 26
#define UI_CARD_FILL   0x242428
#define UI_CARD_OPA    240        // .94
#define UI_CARD_LEAD   80         // the leading slot's width
#define UI_CARD_PAD    14         // inside the card, left and right
#define UI_CARD_MAIN_COL 0xFFFFFF
#define UI_CARD_MAIN_GAP 2          // px under the main line, before the sub line
#define UI_CARD_ICON_GAP 8          // px between a top-line icon and the source words
#define UI_CARD_SUB_COL  0xB4B4B9

lv_obj_t *ui_card_create(lv_obj_t *parent, int w);
lv_obj_t *ui_card_lead(lv_obj_t *card);
#define UI_CARD_TOP_GAP 12   // between the top line's left and right words
int ui_card_top_left_w(int row_w, int left_x, int right_w, bool has_right);
void ui_card_set_top(lv_obj_t *card, const char *left, const char *right);
void ui_card_set_main(lv_obj_t *card, const char *text);
void ui_card_set_sub(lv_obj_t *card, const char *text);
// A gutter of px on the right that the text column keeps clear of (a tick, an equalizer);
// 0 gives it back. The text still ends UI_CARD_PAD before the gutter.
void ui_card_set_trail(lv_obj_t *card, int px);
// The main line's label, for a caller that marquees it (the playing title)
lv_obj_t *ui_card_main_label(lv_obj_t *card);
// The sub line's label, for a caller that sets its own font (the chat's music card, 16 Dec)
lv_obj_t *ui_card_sub_label(lv_obj_t *card);
// A taller (or shorter) card than UI_CARD_H, for this card only (the chat's music card: 120)
void ui_card_set_height(lv_obj_t *card, int h);
// A wider (or narrower) leading slot than UI_CARD_LEAD for this card only (Music Recent's bigger
// covers, 13 Dec); the text column moves and narrows with it, keeping any trail.
void ui_card_set_lead(lv_obj_t *card, int px);
// An icon slot (w px square) at the start of the top line; the left words move right of it.
// Alerts use it with a narrow lead, so the text runs the card's width.
lv_obj_t *ui_card_top_icon(lv_obj_t *card, int w);

// The age on the right of the top line: "7:52 PM" today, "Yesterday", the weekday within a
// week ("Tuesday"), then "Dec 2" (ui_card_fmt.c; no LVGL, so the host tests compile it).
const char *ui_card_age(const struct tm *when, const struct tm *now, char *buf, size_t n);
// the perf log's frame-gap bucket (main.c), in ui_card_fmt.c for the host tests
int perf_gap_bucket(int ms);
