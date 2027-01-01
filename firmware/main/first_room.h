#pragma once
// The room music always starts in first (31 Dec): Puffs' own setting, a room's name as Sonos has it, or none. sonos_direct.c starts by it
// (sd_start_on), the Mac is told it (music.c first_tell). Kept in flash; no log line has the name. Set by voice (live_tools.c), or
//   /api/show "firstroom Den", "firstroom none"
#include <stdbool.h>
#include <stddef.h>
#define FIRST_ROOM_CMD "firstroom "
void first_room_load(void);                    // once at boot, from a task with an internal stack
bool first_room_get(char *out, size_t n);      // any task. "": none. false: flash couldn't be read, so not known
unsigned first_room_change(void);              // another number: it was set since
bool first_room_never(void);                   // nothing was ever set on this Puffs
bool first_room_saved(void);
typedef enum { FIRST_KEPT, FIRST_LATER, FIRST_NOT_KEPT, FIRST_NO_SUCH, FIRST_NO_ROOMS } first_room_t;   // LATER: not written yet. NOT_KEPT: in use, flash didn't take it, tried again
// name "": none. Never on LVGL's task or with the display lock: it waits up to wait_ms for the save. how: "by voice", for the log
first_room_t first_room_set(const char *name, const char *how, int wait_ms);
first_room_t first_room_pick(const char *said, const char *how, char *names, size_t n);   // checked against the rooms Puffs knows (names: those)
void first_room_tool(const char *action, const char *room, char *text, size_t n);   // set, none (a room named with it: only if that one is set), which; text: for GPT to say
const char *first_room_cmd(const char *what, bool *kept);   // "Den", "none". NULL: taken; else why not, no name in it. kept false: taken, not saved
bool first_room_due(void);                     // it isn't kept yet and a try is due: LVGL's task has to run
void first_room_save(void);                    // display lock held: has LVGL's own task write it
