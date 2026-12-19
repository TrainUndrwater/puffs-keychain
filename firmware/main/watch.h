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
void watch_camera_check(void);                 // resting with Wi-Fi off: ask the bridge for a missed camera alert (main.c, every 5 min)
void watch_camera(const char *what);           // /api/show "camera <id>": the bridge saw someone (cam_alert.h)
void watch_open_alert_id(const char *id);      // that alert, in Messages (display lock held)
void watch_open_alert_listen(const char *id);
lv_obj_t *watch_camera_icon(lv_obj_t *parent);   // the pink camera (alert cards, Messages' camera card)  // the same, then listening about it, as Ask (Tell Puffs)
int watch_request(const char *path, bool post, char *out, int cap, int timeout_ms);   // one bridge request (any task but LVGL's): bytes read, -1 on failure

// the camera alert's still (CAM_STILL_PX squared RGB565 in PSRAM, caller frees), or NULL
uint16_t *watch_camera_still(const char *id);

// The Watch home screen's Smart Stack (home_watch.c, owner 18 Dec 8:37 PM): the alerts waiting on you,
// copied out under the lock. t1/t2 are the card's two lines (the title and the question, or the
// question and where it came from). Returns how many (at most max).
typedef struct { char id[24], t1[48], t2[96], type[10], source[12]; bool cam; int64_t at; int age; } watch_alert_t;
int watch_alerts_copy(watch_alert_t *out, int max);
const char *watch_alert_kind(const char *type, const char *source);   // "invite", "reply", "todo", "watch" or "question"
lv_obj_t *watch_alert_tile_icon(lv_obj_t *parent, const char *type, const char *source, bool cam);   // the kind's glyph, white, 22 px
