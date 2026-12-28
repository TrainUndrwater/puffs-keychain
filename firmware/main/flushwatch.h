// The display's sending, watched (13 Dec freezes: the main loop waited 20 s for the display lock).
// Linker wraps (CMakeLists.txt) around three calls the LVGL adapter and LVGL make:
//  - esp_lcd_panel_draw_bitmap: a failed write is logged (the first, then every 50th) and backed
//    off (1 ms, 20 ms after 10 in a row), so LVGL can't redraw in a tight loop holding the lock
//  - esp_lcd_panel_io_register_event_callbacks: the "sent" interrupt is noted on its way to the
//    adapter; a strip still unsent after 500 ms wakes the LVGL task anyway (it waits forever)
//  - lv_draw_layer_alloc_buf: a layer that gets no memory is counted and logged; after a short wait its drawing is
//    skipped, never retried forever under the display lock (layer_fail_logic.h, 27 Dec 16:56 freeze)
#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef struct { uint32_t write_fail, sent_late, layer_fail; } flushwatch_counts_t;
flushwatch_counts_t flushwatch_counts(void);
// The panel windows that reached rows 440-465 lately (bottom-strip hunt, 16 Dec): the last 8,
// controller-side as LVGL asked (x1, y1, x2, y2 exclusive), with whether each write was taken
// and finished. Printed by flushwatch_bottom_log() (chat scroll end).
void flushwatch_bottom_log(const char *why);
// A strip went unsent (the 500 ms check): true once, so the caller redraws the whole screen.
bool flushwatch_take_lost(void);
// The newest strip marked (the LVGL task, at a face refresh's end); flushwatch_mark_done: when the panel
// had it all (esp_timer us), 0 until then (27 Dec, the face's per-loop "glass" time)
void flushwatch_mark(void);
int64_t flushwatch_mark_done(void);
bool flushwatch_rot_init(void);   // the turn buffer (upright panel, picture turned 90/270): before LVGL's draw buffers
