// The camera notes on Puffs (house_notes_logic.h): kept on the SD card, changed by what is said in a call, shown and
// deleted in the Cameras app, and handed to the Mac when it is on, for the clips' descriptions and its own calls.
#pragma once
#include <stdbool.h>
#include "house_notes_logic.h"
#include "sdkconfig.h"

#if CONFIG_PUFFS_LIVE_VOICE
void house_notes_init(void);                      // boot, before a call can start
void house_notes_tick(void);                      // the main loop: reads the file once, starts the short task when there's work
void house_notes_clip(const char *where, const char *line);   // just before a call about a clip ("Add context"): its camera and what it showed
void house_notes_call_begin(const char *about);   // about: a camera video's id, another alert's, or ""
void house_notes_heard(bool them, const char *words);   // live.c words(), its lock held: copies only
void house_notes_call_end(bool keep);              // keep false: mail or the calendar was read, so nothing said stays
bool house_notes_about(void);                     // this call is about a camera video
void house_notes_tool(const char *words, char *text, size_t n);   // live_tools' task: on the card now; text: what GPT says
char *house_notes_for_call(void);                 // words for GPT's instructions, yours to heap_caps_free; NULL: none
int  house_notes_copy(house_t *out);              // the list as it is now; how many
void house_notes_delete(const char *line);        // any task: that line goes, here and on the Mac
#endif
