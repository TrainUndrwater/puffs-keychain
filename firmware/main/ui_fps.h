// A finger swipe fed in where real touches arrive, with every frame timed while it
// runs and settles (POST /api/show "fpsswipe left|right|up|down"). One meter for every
// screen: no per-screen test code (owner, 11 Dec 9:38: "do some tests in terms of
// screen performance").
#pragma once
#include <stdbool.h>
bool ui_fps_swipe(const char *dir);   // false: unknown direction or one already running
bool ui_fps_stroke(int x0, int y0, int x1, int y1, int ms);   // one stroke between two points (perf runs)
