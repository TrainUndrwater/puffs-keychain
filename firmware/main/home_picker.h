// Choosing a face or a drawing from home (29 Dec: from a mockup): hold plain home and it shrinks to a round card, the other
// faces beside it; swipe, tap one, and it grows back as home. The card is home itself drawn smaller, the clock behind the
// face (home_picker_logic.h hp_draw). To the rest of Puffs it is an app panel (nav.c): the pull down, the bottom button,
// going idle and a talk close it as they do any other.
//
// Display lock held for every call but home_picker_forget.
#pragma once
#include <stdbool.h>
#include "lvgl.h"
void home_picker_build(lv_obj_t *panel);   // once: its stage and name, in the panel nav.c made
void home_picker_freed(void);   // closed and its panel deleted: what pointed into it is forgotten (nav.c apps_free)
bool home_picker_open(void);               // home starts to shrink; false: no face placed on home yet
void home_picker_settled(void);            // the panel is at rest over home (the shrink is over, or a pull sprang back)
void home_picker_pull(void);               // a finger takes it down: home's own frame comes back under it
void home_picker_tick(void);               // the minute changed: the cards' clocks too (nav_tick)
void home_picker_closed(void);             // the panel is gone: everything it held goes
bool home_picker_is_open(void);            // any task
void home_picker_press(float size);  // home gives under a finger that rests or presses: 1 as it is (press_force.h)
void home_picker_ready(bool on);          // a finger is holding still on home: home's picture and the neighbours' made ready; false: it moved or let go, they go
bool home_picker_moving(void);             // it shrinks, slides or grows (board.c paces those as the Faces sheet's moves)
void home_picker_forget(void);             // any task: a face's files or its profile changed
void home_picker_keep(bool (*stop)(void)); // a task of its own: every face's still for its card, made once and kept on the SD card
bool home_picker_cmd(const char *what);    // "swipe 1", "swipe -1", "faces", "gallery", "tap": a test's, over Wi-Fi
// nav.c's side
void nav_picker_landed(void);              // the shrink is over: a panel over home now
void nav_picker_home(bool chosen);         // it grew back to home: gone at once
