// Watching: the "waiting on you" queue from the Mac (mail and to-do), and your watches.
//
// The bridge checks mail and the to-do list every few minutes and keeps a
// short queue of items that need you. Here: an orange count badge on home,
// and the Watching app (the queue, your watches with Pause / Delete, settings).
// Every conversation is in Messages (owner, 11 Dec 6:18): an alert arrives there
// as Puffs' message with No / Yes, a yes writes the draft there and you change it
// there by voice, and watches are set up there. Puffs never sends mail.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

void watch_init(void);             // after Wi-Fi: starts polling the bridge
void watch_tick(void);             // main loop, ~10x a second (takes the display lock)
void watch_open_list(void);        // the Watching app
void watch_open_card(int index);   // the item card over home
void watch_propose(const char *id, const char *heard, const char *plan);   // Cancel / Watch it, after a reply
bool watch_active(void);
void watch_idle_close(void);
void watch_show_stack(void);         // /api/show "alerts"
void watch_drag_test(void);          // /api/show "alertdrag": frames while a card is dragged         // a minute untouched: slides away to home (nav)
bool watch_just_closed(void);           // a card, draft or list is up: no asks, no hands-free
bool watch_wants_boot(void);       // BOOT goes to Watching (voice yes/no or a change)
void watch_boot(void);
bool watch_speaking(void);         // the pal is saying a line
bool watch_listening(void);        // the mic is open for an answer or a change
bool watch_working(void);          // waiting on the Mac (a draft is being written)
bool watch_badge_hit(int x, int y);
void watch_attach_tile_badge(lv_obj_t *tile);   // the Apps tile shows the count too
void watch_perf_seed(int n);         // /api/show "alertseed N": made-up alerts for perf runs (memory only, nothing sent)
void watch_perf_pos(void);           // /api/show "alertpos": the first card's place, into the perf list
