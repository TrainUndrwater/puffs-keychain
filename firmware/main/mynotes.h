// The Puffs notes on the memory card, for answers with the Mac off (29 Dec).
// The Mac picks, packs and encrypts them once (companion/puffs_mynotes.py); Puffs keeps the packs as they come, fetches
// only the ones that changed, and opens them only while it answers. No note is changed here; what you ask it to remember,
// forget, add to a list or a note, or change in one waits beside the copy, encrypted too, until the Mac takes it (remember_logic.h).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "sdkconfig.h"

#if CONFIG_PUFFS_LIVE_VOICE
void mynotes_init(void);                     // boot, before the check-ins start
void mynotes_tick(void);                     // the main loop: starts the short task when there is something to do
void mynotes_offer(const char *stamp);       // mac_status, each answered check-in: the Mac's copy, "off", or NULL (says nothing)
bool mynotes_ready(void);                    // a whole copy is here: a call by itself offers the tool
// live_tools' task: what the notes say about query ("": the newest). false: nothing found, text says so
bool mynotes_find(const char *query, char *text, size_t n);
// ---- "remember that..." (needs mynotes_ready, as the tool does)
void mynotes_call_begin(void);               // what they said in the last call is let go
void mynotes_heard(bool them, const char *words);   // live.c words(), its lock held: copies only
char *mynotes_for_call(void);                // what they asked to be remembered, for GPT; yours to heap_caps_free; NULL: nothing
// live_tools' task: action remember, forget or list. text: what GPT is told
void mynotes_memory(const char *action, const char *what, char *text, size_t n);
// ---- "add milk to the shopping list" (31 Dec; notes_add_logic.h)
bool mynotes_add_answers(const char *words);   // it just asked which list, or what: these may be the answer
// live_tools' task. act "": to and lines as GPT gave them. "words": lines is what they said. "more": their answer
void mynotes_add(const char *act, const char *to, const char *lines, char *text, size_t n);
// ---- "change milk to oat milk", "take milk off the list", "put it back" (31 Dec; notes_edit_logic.h)
// live_tools' task. act change, remove or put_back. remove: code "" only asks; with the code it gave, after their own yes, it's done
void mynotes_edit(const char *act, const char *to, const char *line, const char *now, const char *code, char *text, size_t n);
#endif
