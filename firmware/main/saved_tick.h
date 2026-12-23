// saved_tick.h: the "Saved" tick (owner, 22 Dec 3:42 PM): about a second full screen, black, a 150 px #34C759
// circle with a white check (Lucide's), one line under it ("Saved to notes"). Only after the Mac confirms a save
// (its K frame), never on the ask alone, never for drawings. It waits for the turn's voice and never interrupts a
// call; never wakes a resting screen; not in the quiet hours. The success buzz; a tap closes it early; what was on
// screen is still there under it.
#pragma once

void saved_tick_request(const char *line);   // any task: the Mac's K frame
void saved_tick_poll(void);                  // the LVGL task, display lock held (watch.c's tick)
