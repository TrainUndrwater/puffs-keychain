// A finger swipe fed in where real touches arrive, with every frame timed while it
// runs and settles (POST /api/show "fpsswipe left|right|up|down"). One meter for every
// screen: no per-screen test code (11 Dec).
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "lvgl.h"
bool ui_fps_swipe(const char *dir);   // false: unknown direction or one already running
bool ui_fps_stroke(int x0, int y0, int x1, int y1, int ms);   // one stroke between two points (perf runs)
// The screen pass (screen_pass.c) stops for a real finger: our read goes in front (display lock held), and
// the last real press is kept (esp_timer µs; 0 = none since)
void ui_fps_watch_real(void);
int64_t ui_fps_real_press_at(void);
void ui_fps_eat(void);   // the touch line woke the screen (wake_touch_logic.h): what is still down of that touch presses nothing
bool ui_fps_made_up(void);   // the touch now being read is a stroke of ours, no finger
// Where the touch now down first landed (read straight from the touch, so a fast pull from the edge isn't
// first seen 10-30 px in by a timer): false when no touch is down or the read isn't hooked (nav hooks it at boot)
bool ui_fps_down_point(lv_point_t *p);
