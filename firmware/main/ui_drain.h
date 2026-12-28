#pragma once
// A draw callback's "what's under it, drawn first" (27 Dec 2:12 and 2:17 PM: two 20 s freezes in 'nav' with Music's
// volume screen / Speakers sheet up and PSRAM at 9 KB free). LVGL keeps a draw task whose layer buffer it can't get
// ("Allocating layer buffer failed. Try later") and the old loops dispatched it again forever, holding the display
// lock. ui_layer_drain gives up after UI_DRAIN_MS (logged, at most every 5 s): the caller skips its own drawing.
// It also nudges mem_rescue (the failed allocation already freed its reserve and woke it)
#include <stdbool.h>
#include "lvgl.h"

#define UI_DRAIN_MS 1000
bool ui_layer_drain(lv_layer_t *layer, const char *who);   // false: still not drawn after UI_DRAIN_MS
