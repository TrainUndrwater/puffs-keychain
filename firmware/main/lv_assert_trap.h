// Included by LVGL's lv_assert.h (CONFIG_LV_ASSERT_HANDLER_INCLUDE, a path from
// managed_components/lvgl__lvgl/src/misc). LVGL's own handler is "while(1);": on a
// failed allocation it spun forever holding the display lock, and the screen froze
// for 20 s until the freeze guard restarted it (11 Dec 6:27 and 6:37). Trap instead:
// an immediate restart, logged as a panic with a backtrace.
#pragma once
#include <assert.h>
#undef LV_ASSERT_HANDLER
#define LV_ASSERT_HANDLER __builtin_trap();
