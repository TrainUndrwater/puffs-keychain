// Pure decisions for a let-go drag (no LVGL), shared by ui_drag and tested on the host.
#pragma once
#include <stdbool.h>
// A sheet with a position of its own, 0 = closed, d = open: the finger took it from start to
// pos and let go at v (px/ms, + = toward open). Ends open? A drag that moved it a quarter of
// the way or more completes in that direction unless the flick at the end goes back the other
// way; a shorter one goes by where the flick would come to rest (past half: open).
bool drag_settle_open(float start, float pos, float v_px_ms, float d);

// Now's strip at the bottom (watch.c), where a swipe up closes it
#define DRAG_HOME_STRIP_Y 400

// Lists past their end (owner, 16 Dec 8:25 PM, "quick and rubbery"; card 9:08 PM): past the end the
// list follows the finger at about half speed, stiffening (drag_rubber: d * (1 - 1/(x*0.55/d + 1)),
// d = DRAG_RUBBER_D), and on letting go it springs back most of the way in ~120 ms, then eases the
// rest (drag_rubber_back: 0..1 over DRAG_RUBBER_BACK_MS, ~80 % by 120 ms).
#define DRAG_RUBBER_D       120.0f
#define DRAG_RUBBER_BACK_MS 370
float drag_rubber(float x);        // px shown for x px of finger past the end (x >= 0)
float drag_rubber_raw(float shown);   // the inverse: finger px for px shown
float drag_rubber_back(float t);   // t 0..1 -> 0..1, fast out, slow in

// Pulling a sheet open (owner, 16 Dec 10:04 PM: "fast to respond, then a little stickier"): it follows
// the finger 1:1 for the first quarter of its travel, then eases over a tenth of it to 0.6x the finger
// (light resistance), with no kink. On letting go it settles on a critically damped spring
// (DRAG_SHEET_RESPONSE s, damping 1): about 30 % of the way in 55 ms, then slowing, done in ~250 ms,
// and a flick's speed is capped at DRAG_SHEET_VMAX px/ms so it never glides fast for long.
#define DRAG_SHEET_KNEE     0.25f
#define DRAG_SHEET_BLEND    0.10f
#define DRAG_SHEET_SLOW     0.60f
#define DRAG_SHEET_RESPONSE 0.32f
#define DRAG_SHEET_DAMPING  1.00f
#define DRAG_SHEET_VMAX     3.0f
float drag_sheet_follow(float x, float d);   // sheet px for x px of finger from closed (x >= 0)

// A tap, not a drag: the finger ended within DRAG_TAP_SLOP px of where it went down. LVGL still sends
// CLICKED after a hand-made drag (a chat pull from the alerts badge, a pal swipe, a card swipe, a volume
// drag: only its own scrolls cancel it), so the tap Click asks this first (16 Dec 10:25 PM)
#define DRAG_TAP_SLOP 14
bool drag_is_tap(int dx, int dy);

// Every slider (owner, 17 Dec 4:09 PM): the first DRAG_SLIDE_PX of travel decide. Within ±35° of
// sideways the slider takes the drag and keeps it till the finger lifts, however it moves after;
// steeper, the slider lets go and the page scrolls or swipes. 1 = the slider's, -1 = not, 0 = too soon.
#define DRAG_SLIDE_PX 10
int drag_slide_decide(int dx, int dy);

// Alerts from home (owner, 19 Dec 2:32 PM: the pull "not a drag at all"): the list comes down from above the
// screen with the finger, the drawer's follow (drag_sheet_follow over the screen's 466 px): its offset, -466..0.
int watch_pull_y(int dy);
// Opening Alerts again keeps the list already built unless something came in (stale), it is another page,
// the backdrop under it changed (the rows are see-through only over the gradient) or it is a minute old (the ages).
#define LIST_REFILL_MS 60000
bool list_refill_needed(bool stale, int filled_page, int page, bool filled_grad, bool grad, long long age_ms);

// Swipe-up-to-close on full-screen panels (Settings, Haptics, Notetaker, Pals; owner, 19 Dec 3:39 PM: "too easy
// to swipe up ... I'm just trying to scroll"): a close starts only from the bottom edge band, the nearest the
// glass gets to "from off the screen"; anywhere above it is a scroll. It closes only on a mostly-upward drag
// of at least CLOSE_SWIPE_MIN_PX (then the usual past-half/flick rule).
#define CLOSE_EDGE_PX      28
#define CLOSE_SWIPE_MIN_PX 40
bool close_edge_start(int y, int screen_h);
bool close_swipe_ok(int dx, int dy);

// A pull down that closes an app: one that starts in the top strip, above
// any list (y0 < band), is always the app's; one that starts on a list is the app's only if the list is at its top.
bool drag_pull_is_app(int y0, int band, bool on_list, int list_scroll_y);

// A touch that comes down in the top DRAG_TOP_PX is the pull down's from start to end: no volume slider takes it, even
// when it passes over one (29 Dec: a pull down became the volume, 7 to 45). Music's ring and sliders: music_logic.h.
#define DRAG_TOP_PX 70
bool drag_from_top(int y0);
// A slider moved BY the finger, never TO it: from the value it had, a finger's travel of px is the whole range. Past an
// end it stays there, and comes back the moment the finger turns.
typedef struct { float v; int lo, hi, px, p; } drag_val_t;
void drag_val_begin(drag_val_t *d, int v, int lo, int hi, int px, int p);
int drag_val_move(drag_val_t *d, int p);
