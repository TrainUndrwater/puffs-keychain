// The Haptics lab app (haptic_lab.c): a panel nav.c opens from Settings (21 Dec).
#pragma once
#include <stdbool.h>
#include "lvgl.h"

void hlab_build(lv_obj_t *panel);   // once, on first open (display lock held)
void hlab_freed(void);   // closed and its panel deleted: what pointed into it is forgotten (nav.c apps_free)
void hlab_shown(void);               // every open: the library
void hlab_back(void);                // the chevron / swipe right: one level up, Haptics' home to Settings
bool hlab_show(const char *what);    // tests and screenshots: "", "advanced", "taps", "settings", "make", "feel:<i>", "edit:<i>"
// nav.c: from Haptics' home, back to Settings
void nav_hlab_to_settings(void);
bool hlab_showing(void);             // the Haptics app is on screen: its rows play their own pattern
