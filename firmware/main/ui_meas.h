// ui_meas.h: one real-use fps line for a transition (19 Dec 2:26 PM: "the alert screen is pretty janky.
// Take a look at the frame rates"). Frames from begin to end, the slowest and the first, to battery.log
// (use_log, no serial), in the "<name>: N fps" form tools/fps_report.py ranks. One at a time (LVGL task).
#pragma once
void ui_meas_begin(const char *name);   // a new begin drops one still running
void ui_meas_end(const char *name);     // logs if this is the one running and it ran 60 ms or more
