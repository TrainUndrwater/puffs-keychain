#pragma once
// May a talk be about a camera video, or about any other alert (which can hold mail)? The Mac says so in each check-in. What it last
// said is kept here, a no as well as a yes, so a restart with the Mac off doesn't send such a talk the Mac's way (31 Dec).
// Never said: no
#include <stdbool.h>
void live_allow_load(void);                    // once at boot, from a task with an internal stack
void live_allow_said(int video, int alerts);   // 1 yes, 0 no, -1 not in the answer: as it was. Any task, nothing written here
bool live_allow_video(void);
bool live_allow_alerts(void);
bool live_allow_saving(void);                  // a change isn't kept yet
void live_allow_save(void);                    // the main task (a stack in PSRAM can't write flash)
