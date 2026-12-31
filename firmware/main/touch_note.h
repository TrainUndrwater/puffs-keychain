// touch_note.h: see touch_note_logic.h. LVGL task. Reading only: the bytes the driver already fetched, nothing more asked
#pragma once
#include <stdbool.h>
#include <stdint.h>
void touch_note_read(bool down, int x, int y, bool made_up);   // ui_fps.c, each read of the touch
int touch_note_case(void);          // the case's most movement since this finger landed, thousandths of g (-1: not known)
void touch_note_home(int what);        // nav.c: this touch is on home, and what it became (TN_*)
void touch_note_woke(void);            // main.c
