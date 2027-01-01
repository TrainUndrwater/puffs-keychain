// Watching: the "waiting on you" queue from the Mac (mail and to-do), and your watches.
//
// The bridge checks mail and the to-do list every few minutes and keeps a
// short queue of items that need you. Here: an orange count badge on home,
// and the Watching app (the queue, your watches with Pause / Delete, settings).
// Every conversation is in Messages (11 Dec): an alert arrives there
// as Puffs' message with No / Yes, a yes writes the draft there and you change it
// there by voice, and watches are set up there. Puffs never sends mail.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

void watch_init(void);             // after Wi-Fi: starts polling the bridge
void watch_tick(void);             // main loop, ~10x a second (takes the display lock)
void watch_open_list(void);        // the Watching app
void watch_open_alerts(void);      // the Alerts app
void watch_open_now(void);         // Now, as a quick pull down on home (display lock held)
void watch_open_card(int index);   // the item card over home
void watch_propose_gone(void);               // it was answered by voice: the buttons go
void watch_answer(const char *id, bool yes);  // Cancel / Watch it, straight to the Mac
void watch_propose(const char *id, const char *heard, const char *plan);   // Cancel / Watch it, after a reply
void watch_close_now(const char *why);   // Alerts or Watching gone at once, if open
bool watch_active(void);
// Now, Alerts and Watching as one sheet of nav.c's (sheet_rest.h). Display lock held
float watch_sheet_at(void);
bool watch_sheet_loose(void), watch_sheet_moving(void);
void watch_sheet_finish(bool open);
void watch_give_way(const char *why);   // another screen comes: it goes at once, unless it is leaving already
void watch_idle_close(const char *why);   // the lift up and away; why: one word for the log
bool watch_sheet_busy(void);    // nav.c apps_free: not to be freed yet
void watch_freed(void);         // closed and its list deleted: the rest of it goes, what pointed into it is forgotten
bool watch_alerts_open(void);   // the Alerts page is up (not the Watching app)
void watch_rest_close(void);    // the screen resting: Alerts closes at once (takes the lock)
void watch_backdrop_lift(void);   // LVGL task: Alerts' gradient back to the top layer (something of the screen's own comes in)
void watch_warm_free(void);   // any task: pooled picture blocks go back to the heap (a voice ask, a drawing starts)
void watch_show_stack(void);         // /api/show "alerts"
void watch_drag_test(void);          // /api/show "alertdrag": frames while a card is dragged         // a minute untouched: slides away to home (nav)
bool watch_just_closed(void);           // a card, draft or list is up: no asks, no hands-free
bool watch_wants_boot(void);       // BOOT goes to Watching (voice yes/no or a change)
void watch_boot(void);
bool watch_speaking(void);         // the pal is saying a line
bool watch_listening(void);        // the mic is open for an answer or a change
bool watch_working(void);          // waiting on the Mac (a draft is being written)
// Voice chat (beta): a Watch-style alert card for its answer (see watch.c)
#define WATCH_ALERT_CARD_OVERHANG 20   // the tile reaches this far above the card (and 8 px left)
lv_obj_t *watch_alert_card_make(lv_obj_t *parent, int w, const char *title, const char *body, const char *age,
                                const lv_image_dsc_t *face, uint32_t tile_rgb, int body_max);
void watch_attach_tile_badge(lv_obj_t *tile);   // the Apps tile shows the count too
void watch_perf_seed(int n);         // /api/show "alertseed N": made-up alerts for perf runs (memory only, nothing sent)
void watch_perf_pos(void);           // /api/show "alertpos": the first card's place, into the perf list
int watch_camera_checks_done(void);           // how many of those checks are over (main.c ends the Wi-Fi window)
void watch_poll_soon(void);                    // fetch the alert list at the next chance (a Bluetooth nudge, main.c)
void watch_camera_check(void);                 // resting with Wi-Fi off: ask the bridge for a missed camera alert (main.c, every 5 min)
void watch_camera(const char *what);           // /api/show "camera <id>": the bridge saw someone (cam_alert.h)
void watch_open_alert_id(const char *id);      // that alert, in Messages (display lock held)
void watch_open_alert_listen(const char *id);
void watch_open_alert_messages(const char *id);   // that alert in Messages, not listening (display lock held)
void watch_camera_prefetch(const char *id);   // the camera card's still from the SD card, for Messages opening (any task)
// The pull down from home (nav.c drag_cb, LVGL task): begin on the first move down, move with the finger's dy,
// end open (springs in) or not (springs back up and closes); v px/ms, + = down
void watch_pull_begin(void);
void watch_pull_move(int dy);
void watch_pull_end(bool open, float v);   // the Alerts list, as the badge or pill tap opens it (LVGL task)
void watch_hush(void);   // a video you opened: Puffs stops talking at once (an answer, or an alert's words)
void watch_open_camera(const char *id, const char *line, const char *where);   // the camera player (any task)
bool watch_done_practice(int s);   // "donetest N"
bool watch_cam_practice(int n);    // "camlist 1": a made-up alert of Puffs' own as with "Full screen alerts" off; 0: gone again
bool watch_done_said(const char *id);   // any task: they said so in a talk about that alert. false: none there, or a screen pass runs
bool watch_test_player(void);   // the screen pass: the newest cached camera clip in the player, marking nothing
int watch_request(const char *path, bool post, char *out, int cap, int timeout_ms);   // one bridge request (any task but LVGL's): bytes read, -1 on failure
// the same GET, and the HTTP status (0: no answer at all): a 404 is "no such frame", 0 is "try again"
int watch_request_st(const char *path, char *out, int cap, int timeout_ms, int *status);
// a clip's frames from `first` on, in one answer: each(ctx, i, total, jpeg, n) as each is in (total 0: an older Mac, this one
// only); false ends it. status as above. buf holds one frame at a time
typedef bool (*watch_frame_fn)(void *ctx, int i, int total, char *jpg, int n);
void watch_request_frames(const char *path, int first, char *buf, int cap, int timeout_ms, int *status, watch_frame_fn each, void *ctx);
int watch_post(const char *path, const char *body, char *out, int cap, int timeout_ms);
int watch_post_bin(const char *path, const void *body, int len, char *out, int cap, int timeout_ms);   // a binary body (a screenshot's rows)   // the same, POSTing a body
void watch_night(bool on);   // resting in quiet hours: this module asks the Mac nothing by itself, and a camera event waits for morning
bool watch_is_night(void);
// Camera alerts Puffs makes itself while the Mac is off (nest.c; any task). pop: full screen too
void watch_cam_local(const char *id, const char *where, const char *line, int64_t at, bool pop);
void watch_cam_local_more(const char *id, const char *line, bool pic);   // line NULL: the same words
void watch_cam_local_drop(const char *id);
void watch_reminder(const char *id, const char *title, const char *line, int64_t at);   // remind.c: one that went off
bool watch_reminder_up(const char *id);
void watch_reminders_job(void);    // remind_job, on the worker
bool watch_cam_known(const char *id);
bool watch_about_words(const char *id, char *out, size_t n);   // any task: what that alert or camera video says, as shown here. false: not known (now)
void watch_camera_seen(const char *id);   // mac_status: the check-in named a camera event (plays it if new)

// the camera alert's still (CAM_STILL_PX squared RGB565 in PSRAM, caller frees), or NULL
uint16_t *watch_camera_still(const char *id);
// for the player: at full size in one clip buffer when PSRAM has room (*side CAM_ALERT_PX), else as above
bool watch_cam_fetching(void);   // any task: a camera alert's picture or clip is being fetched
const char *watch_worker_doing(int *ms);   // any task: what the watch worker is on, and since when (the log)
void watch_cache_clip(const char *id);   // any task: its clip onto the SD card, by the task that plays it
uint16_t *watch_camera_still_full(const char *id, int *side);
// Any task: GET path from the bridge (signed, sealed away from home, as every ask here) into out; the bytes read, or -1.
// status: the HTTP status, 0 when nothing came back (place_card.c: a place card's map)
int watch_bridge_get(const char *path, uint8_t *out, int cap, int timeout_ms, int *status);

