// The Now page (29 Dec): what a pull down on home brings in. watch.c owns the sheet it comes in on (the pull, the close,
// its picture); this is what stands on it: the battery, up to three cards, and the shortcuts (now_logic.h says which).
#pragma once
#include "event_logic.h"
#include "now_logic.h"
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

void now_opening(void);              // a pull begins, before now_page
void now_opened(void);               // settled open: asks once what plays and for the forecast, for the words inside its rows
void now_closed(void);
void now_page(lv_obj_t *list);       // LVGL task: the page, made new (watch.c list_fill)
bool now_changed(void);              // LVGL task, while it's up: what it would show isn't what it shows
void now_seed(int k);                // /api/show "nowseed k": made-up states, taps do nothing; 0: the real ones

// watch.c's side: the newest alert (never a camera's: those play full screen and go)
typedef struct { char id[24], title[64], sub[164]; int64_t at; char type[10], source[12]; } now_alert_t;
bool watch_newest_alert(now_alert_t *a);
#define NOW_EVENTS 8
void now_seed_event(int which, const char *map);   // /api/show "eventcard": a made-up event's card, in Messages at once or at the made-up cell's tap
lv_obj_t *watch_now_tile(lv_obj_t *parent, const now_alert_t *a);                         // 48 px: its icon on its colour
bool watch_pull_land(void);          // opening and all but there: it's there now (LVGL task). A touch on it is then a touch at rest
bool watch_list_moving(void);        // the sheet is being pulled or settles: a touch then is no tap
void now_ready(void);                // the watch task, now and then on a quiet home: words asked for and pictures made before the next pull
bool watch_home_quiet(void);         // home, or Now at rest over it, and no finger on it
bool watch_now_up(void);             // its page is made (display lock held)
bool watch_push_messages(const char *card);      // Now goes off to the left as Messages comes in; false: not now
