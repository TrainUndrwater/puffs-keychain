// gallery_menu.h: a push on a drawing in the Gallery (29 Dec): the drawing as a card with one button, Delete;
// and the pill that takes a delete back for 6 s. Only what is seen and touched: which drawing, and its files, are gallery.c's.
// LVGL's task, display lock held, for all of it.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

typedef struct {
    uint16_t *card;               // GALLERY_CARD square, from heap_caps: the menu's own from here on. NULL: no room, `small` stands in
    const lv_image_dsc_t *small;  // its thumbnail (outlives the menu); NULL: grey
    lv_point_t from;              // the middle of where the drawing is now
    int side, rest;               // the size it's at now (pressed: smaller), and the size to go back to
    bool dark;                    // from an open drawing: plain black behind it, else the grid dimmed
    void (*del)(void);            // Delete was tapped: the card is about to shrink away
    void (*gone)(bool deleted);   // the menu is off the glass
} gallery_menu_t;
void gallery_menu_open(lv_obj_t *panel, const gallery_menu_t *m);
void gallery_menu_card(uint16_t *card);        // a sharper one came (taken)
void gallery_menu_back(void);                  // eases back; nothing deleted
void gallery_menu_drop(void);                  // off at once: a call, sleep, the app closing
bool gallery_menu_up(void);                    // on the glass, or on its way
bool gallery_menu_tap_delete(void);            // the screen pass: as a tap on it, if it would answer one now

void gallery_undo_show(lv_obj_t *panel, void (*undo)(void), void (*over)(void));   // over: its 6 s ran out
void gallery_undo_hide(void);
bool gallery_undo_tap(void);                   // the screen pass
