// The talk just before, from Messages' history on the card, for a talk Puffs runs itself (earlier_logic.h, 31 Dec)
#pragma once
char *earlier_talk_for_call(void);   // the talk's own task, never LVGL's; yours to wipe and heap_caps_free; NULL: nothing to tell
