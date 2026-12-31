// ui_meas.h: one real-use fps line for a transition (19 Dec: opening an alert was jerky).
// Frames from begin to end, the slowest and the first, to battery.log
// (use_log, no serial), in the "<name>: N fps" form tools/fps_report.py ranks. One at a time (LVGL task).
#pragma once
#include <stdbool.h>
void ui_meas_begin(const char *name);   // a new begin drops one still running
typedef struct { int frames, draw_ms; } ui_meas_took_t;   // pictures, their drawing altogether
bool ui_meas_take(const char *name, ui_meas_took_t *o);   // the end without its line, for one that says its own; false: another is running
void ui_meas_end(const char *name);     // logs if this is the one running and it ran 60 ms or more

// The tear meter (27 Dec, a counters-only build, CONFIG_PUFFS_TEAR_METER): board.c judges every frame against the
// panel's scan and hands the verdict here; the running measurement adds it up and ui_meas_end logs one more line,
// "tear: <name> N frames, F fps, T% at risk, W% waited, us/row R". Nothing here waits or changes a frame.
#include "lvgl.h"
void ui_meas_tear_frame(int rows, int d_us, int risk, bool waited);   // board.c, per frame (risk: tear_frame_risk)
bool ui_meas_busy(void);                         // a measurement other than an idle one is running
bool ui_meas_begin_idle(const char *name);       // only if none is running (true: begun); any begin takes its place (the face's loop)
void ui_meas_drop_idle(void);                    // an idle one that won't reach its loop's end: dropped, nothing logged
void ui_meas_tag(const char *a, const char *b);  // words after the name in the tear line (open, close, a page); b may be NULL
void ui_meas_end_as(const char *name, const char *a, const char *b);   // ui_meas_end with those words (if it's the one running)
void ui_meas_scroll(lv_obj_t *list, const char *name);   // one measurement per scroll: SCROLL_BEGIN to SCROLL_END
void ui_meas_for(const char *name, int ms);      // a change with no end of its own (a new cover): measured for ms
void ui_meas_track(bool *was, bool now, const char *name);   // begins as now turns true, ends as it turns false
void ui_meas_finger(bool down, int x, int y);   // each touch read: a finger holding still is no gap between pictures
