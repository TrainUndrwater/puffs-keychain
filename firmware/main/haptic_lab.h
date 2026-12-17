// The Haptics lab app (haptic_lab.c): a panel nav.c opens from the drawer.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

void hlab_build(lv_obj_t *panel);   // once, on first open (display lock held)
void hlab_shown(void);               // every open: the library
void hlab_back(void);                // the chevron / swipe right: one level up, the library to the drawer
bool hlab_show(const char *what);    // tests and screenshots: "", "make", "feel:<i>", "edit:<i>"
// nav.c: from the library, back to the app drawer
void nav_hlab_to_drawer(void);
bool hlab_showing(void);             // the Haptics app is on screen: its rows play their own pattern
