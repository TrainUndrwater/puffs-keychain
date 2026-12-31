// Clear all alerts (29 Dec), decided here and tested on the host: when a pill
// shows, the 6 s an Undo waits, and the one request the Mac gets after them. No LVGL, no words.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define ACLEAR_UNDO_MS   6000
#define ACLEAR_OTHER_MS  5000    // "Clear other N" rests this long; another swipe starts it again
#define ACLEAR_FLY_MS    200     // a card's flight
#define ACLEAR_GAP_MS    45      // the next one starts this much later
#define ACLEAR_RETRY_MS  30000
#define ACLEAR_REFUSED   5       // answered, but not with a yes, this often: given up (the alerts come back with the next list)

typedef struct {
    bool on;             // the 6 s (the cards' flight before them too)
    bool send;           // something of the Mac's is in it: false for made-up alerts, and Puffs' own alone
    int64_t until;       // ms
    int64_t at;          // what the owner had been shown, the Mac's clock (ms)
    int64_t pending;     // to send, not answered yet (0: none); kept over a restart once a try failed
    int64_t try_at;
    int refused;
} aclear_t;

bool aclear_all_pill(int waiting, bool on);                    // under the last alert
int  aclear_other(int waiting, bool on, bool all_pill_seen);   // N, or 0: not now
void aclear_tap(aclear_t *s, int64_t now, int64_t at, bool send);
void aclear_shown(aclear_t *s, int64_t now);                   // the Undo is on the screen: its 6 s from here
bool aclear_due(const aclear_t *s, int64_t now, bool open, bool talk, bool awake);
bool aclear_end(aclear_t *s, bool undo);                       // true: put the list back. Once per tap
bool aclear_holds_list(const aclear_t *s);                     // the Mac's list isn't taken in meanwhile
bool aclear_send_now(const aclear_t *s, int64_t now);
bool aclear_answer(aclear_t *s, int64_t at, int status, int64_t now);   // status 0: nothing came back. true: over
