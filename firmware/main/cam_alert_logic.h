// Camera alerts full screen (17 Dec): the pure rules, compiled on the host too.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CAM_ALERT_MS      30000   // on screen this long, then it slides into the alert stack
// ...once its clip has played through once
// A download that stopped (no new frame in CAM_ALERT_STALL_MS) still goes at 30 s; never past
// CAM_ALERT_HARD_MS. One you opened stays until you close it; a swipe or tap closes it at once (cam_alert.c)
#define CAM_ALERT_HARD_MS  60000
#define CAM_ALERT_STALL_MS 5000
static inline bool cam_alert_close_due(long long on_ms, bool passed_once, long long since_frame_ms)
{
    if (on_ms < CAM_ALERT_MS) return false;
    return passed_once || on_ms >= CAM_ALERT_HARD_MS || since_frame_ms >= CAM_ALERT_STALL_MS;
}
#define CAM_WORDS_Y (-64)         // the words pill's bottom, from the screen's bottom: its corners clear the round edge (was -44)
#define CAM_STILL_WAIT_MS 30000   // a live alert waits this long for its picture before it's only the card (19 Dec)
#define CAM_ALERT_WAIT_MS 5000    // a picture that can't be shown by then becomes only the card
#define CAM_ALERT_PX      464     // the clip's frames fill the round screen (19 Dec: back to full screen; a multiple of 16)
#define CAM_STILL_PX      352     // the alert's one sharp picture (puffs_cameras STILL_PX; 18 Dec, camera-still-live.png)
// PSRAM for a clip's two frame buffers (19 Dec): the full 464 px pair (2 x 430 KB) only while
// CAMPLAY_FLOOR stays free after it and one block holds a buffer; short of that, the 352 px pair
// (clips saved before 19 Dec still play; a 464 px clip then keeps its still), or nothing.
#define CAMPLAY_FLOOR (300 * 1024)   // as PAL_SWITCH_FLOOR and BANDS_FLOOR
// A clip's room is judged once the pal behind the player has let its frames go:
// wait for that, at most CAMPLAY_PAL_WAIT_MS
#define CAMPLAY_PAL_WAIT_MS 1000
static inline bool camplay_pal_ready(bool player_mode, bool pal_active, bool pal_released, long long since_ms)
{
    return !player_mode || !pal_active || pal_released || since_ms >= CAMPLAY_PAL_WAIT_MS;
}
static inline bool camplay_fits(size_t free_now, size_t largest, int side, int bufs)
{
    size_t one = (size_t)side * side * 2 + 16;
    return largest >= one && free_now >= one * bufs + CAMPLAY_FLOOR;
}
// How many buffers a clip gets; one_ok
// (a Gallery drawing open at 352 px): one, if two don't fit, rather than none. 0: no room
static inline int camplay_bufs(size_t free_now, size_t largest, int side, int bufs, bool one_ok)
{
    if (camplay_fits(free_now, largest, side, bufs)) return bufs;
    return one_ok && bufs > 1 && camplay_fits(free_now, largest, side, 1) ? 1 : 0;
}

// The CAM_STILL_PX still enlarged to CAM_ALERT_PX (bilinear). It reads ahead of where it writes, so the still may sit
// in the last CAM_STILL_AT.. pixels of out itself: decoded there and enlarged in place, no second picture
// The media bubble in Messages (22 Dec; as a message bubble):
// a drawing or a camera still fills a Puffs message bubble at its widest, left like one. 4:3, not
// square: a 366 px square is four fifths of the round glass and loses its top.
#define MEDIA_BUBBLE_W 366   // a Puffs text bubble at its widest (nav.c CHAT_BUBBLE_MAX)
#define MEDIA_BUBBLE_H 274   // 4:3; a square source loses an eighth top and bottom (centre crop)
// Its tail (22 Dec): a Puffs reply's, bottom-left,
// sticking out MEDIA_BUBBLE_TAIL px past the bubble's left side (nav.c CHAT_TAIL_OUT). The picture runs into it, so the
// picture is MEDIA_BUBBLE_IW wide: the tail's columns, then the bubble's.
#define MEDIA_BUBBLE_TAIL 13
#define MEDIA_BUBBLE_IW (MEDIA_BUBBLE_TAIL + MEDIA_BUBBLE_W)   // 379
// Its pixels, in four parts (22 Dec: one 304 KB RGB565A8 block didn't fit in a call, PSRAM's largest was 264
// KB): only the corner rows need alpha. Top: the bubble's first r rows, RGB565A8; two middles: plain RGB565, the
// bubble's width (no alpha, nothing outside the shape); bottom: the last r rows with the tail's columns, RGB565A8. The
// shape is still baked once (no clip_corner or mask, which cost every frame, and no painted corners, which can't sit
// over the weather sky). 379 x 274 at r 28: 217 KB in all (was 304), the largest part 78 KB (was 304).
#define MEDIA_PARTS 4
typedef struct { uint8_t *p[MEDIA_PARTS]; } media_pic_t;
typedef struct { int x, y, w, h; bool alpha; } media_part_t;
// tail: its columns, on the left (a reply's); below 0, that many on the right (your own: gallery_talk.c), here and below
media_part_t media_part(int i, int iw, int h, int r, int tail);   // part i's place in the iw x h picture
size_t media_part_bytes(media_part_t q);   // w x h x 2, x 3 with its A8 plane
size_t media_pic_bytes(int iw, int h, int r, int tail);     // all four
size_t media_pic_largest(int iw, int h, int r, int tail);   // the biggest one block needed
// All four parts taken (PSRAM on Puffs), or none: false
bool media_pic_alloc(media_pic_t *m, int iw, int h, int r, int tail);
void media_pic_free(media_pic_t *m);
bool media_pic_ok(const media_pic_t *m);
// Row y of the iw-wide picture (line: iw RGB565 pixels) into whichever part holds it, only the columns it keeps
void media_pic_put_row(media_pic_t *m, int iw, int h, int r, int tail, int y, const uint16_t *line);
// The parts hold the picture: the corner parts' A8 planes made, and what's outside the shape black
void media_pic_round(media_pic_t *m, int iw, int h, int r, int tail, int up);
// src (s x s RGB565) made iw wide with a box filter (nearest where s < iw), its middle h rows kept, into m, rounded
void media_pic_make(media_pic_t *m, int iw, int h, int r, int tail, int up, const uint16_t *src, int s);
// The same bubble tiny (RGB565A8, its shape baked), for where the whole one isn't in memory: a drawing's bubble is never
// black (30 Dec). Never drawn enlarged: LVGL's scaling took Messages to 11 fps (31 Dec). From the full screen's picture (src, s x s) or, src NULL, from the whole one's parts
#define MEDIA_SMALL_W 72
#define MEDIA_SMALL_H 52
#define MEDIA_SMALL_BYTES (MEDIA_SMALL_W * MEDIA_SMALL_H * 3)   // 11 KB
// w x h of it: MEDIA_SMALL_W x _H, or another of its picture's own proportions (gallery_talk.c)
void media_small_make(uint8_t *out, int sw, int sh, const uint16_t *src, int s, const media_pic_t *m, int iw, int h, int r, int tail, int up);
// ...and enlarged, once, into the whole one's own parts, which the picture itself is then decoded over (nav.c camcard_soften).
// small: a copy of it (what's outside its shape is written over)
void media_soft_make(media_pic_t *m, uint8_t *small, int sw, int sh, int iw, int h, int r, int tail, int up);
// The tail's shape, shared with nav.c's text bubbles (Apple's swoosh). In tail space: x outward from the bubble's side,
// y up from its bottom; r the bubble's corner radius, out how far the tip sticks out, up where it leaves the side, lap
// how far it overlaps the bubble's own rounded corner
bool bubble_tail_inside(float x, float y, float r, float out, float up, float lap);
// How much of pixel x, y of the iw x h picture the shape covers, 0..255 (4 x 4 samples on its edges): a bubble of
// radius r from column tail on, with a reply's tail (tail px out, leaving the side up px high) in columns 0..tail-1
uint8_t media_bubble_alpha(int x, int y, int iw, int h, int r, int tail, int up);

// Tell Puffs on a video (20 Dec): the frame on screen shrinks into its card in Messages. v 0: full
// screen (a square), 1: the card's picture with its tail, MEDIA_BUBBLE_IW x MEDIA_BUBBLE_H (cx, cy: its middle). Returns the width;
// *h the height, *x, *y the top-left corner
int cam_fold_at(float v, int cx, int cy, int *x, int *y, int *h);
// ...and its picture: the CAM_STILL_PX copy at w x h, a centre crop as the bubble's, into out (stride CAM_ALERT_PX).
// Nearest: it's moving.
void cam_fold_px(uint16_t *out, const uint16_t *still, int w, int h);
void cam_fold_row(uint16_t *d, int x0, int x1, int y, const uint16_t *sheet, const uint16_t *still, int vx, int vy, int w, int h);
#define CAM_STILL_AT (CAM_ALERT_PX * CAM_ALERT_PX - CAM_STILL_PX * CAM_STILL_PX)
void cam_still_into(uint16_t *out, const uint16_t *px);

// Full screen only on a plain, awake home: never over Music, a chat, an app, an ask, or a dark
// or dozing screen (cam_alert_pending decides whether to wake it first).
bool cam_alert_may_show(bool awake, bool home, bool busy, bool music, bool panel);
// A camera alert that arrived while the screen was dark or dozing (18 Dec):
// it wakes the screen and shows, plugged in or on battery (18 Dec; with Wi-Fi off
// while resting the alert comes from the 5-minute check, main.c). If the screen didn't wake, on
// battery it still shows if you wake it within CAM_ALERT_LATE_MS; older, only the card.
#define CAM_ALERT_LATE_MS 300000
typedef enum { CAM_WAIT, CAM_TRY, CAM_DROP, CAM_WAKE } cam_pending_t;
cam_pending_t cam_alert_pending(bool awake, bool on_battery, bool wake_asked, int64_t age_ms);
// Quiet hours, 9:30 PM to 7 AM local (18 Dec: no screen wake at night;
//  from 9:30 PM, Wi-Fi off on battery): a camera alert only goes into the stack, with no wake, no
// full screen and no pill. A clock not yet set (no SNTP) counts as night. In minutes past midnight.
#define CAM_QUIET_FROM (21 * 60 + 30)
#define CAM_QUIET_TO   (7 * 60)
bool cam_quiet_hours(bool clock_set, int hour, int min);
// Wi-Fi while the screen rests (18 Dec): plugged in or awake, on;
// on battery the time on (alerts come at once), off (screen dark) off but up every 5 minutes to ask
// the bridge for an alert (main.c), quiet hours off but up once an hour, for battery.log and a waiting build only
// (20 Dec; until then nothing from 9:30 PM to 7 AM). wifi_off_rest (the battery-test
// switch REST_WIFI_OFF) treats the time like off.
typedef enum { CAM_WIFI_ON, CAM_WIFI_OFF, CAM_WIFI_CHECK, CAM_WIFI_NIGHT } cam_wifi_t;
#define CAM_STAGE_AWAKE 0
#define CAM_STAGE_ZZZ   1
#define CAM_STAGE_DOT   2
cam_wifi_t cam_rest_wifi(bool on_battery, int stage, bool quiet, bool wifi_off_rest);
// "camera <id>" from the bridge (POST /api/show): the id, letters and digits only, 20 at most.
bool cam_alert_parse(const char *what, char *id, size_t n);
// An alert id from the bridge: letters and digits only, 20 at most (it goes into a path).
bool cam_alert_id_ok(const char *id);
// The countdown ring's lit part, in degrees from 12 o'clock (360 full, 0 empty).
int cam_alert_ring_deg(int64_t shown_ms, int total_ms);

// The camera's JPEG in-buffer (128 KB), block and decoder go after CAMPLAY_IDLE_MS with nothing read or
// decoded and no clip on (memory audit, 19 Dec); clip_on: a player is up
#define CAMPLAY_IDLE_MS 60000
bool camplay_idle_release_due(bool clip_on, long long idle_ms);

// The newest Messages camera card's still came in: shown = the sheet's open fraction, hidden = the sheet is
// hidden. The words for battery.log: did it land before Messages was on the glass (memory audit, 19 Dec)?
const char *camcard_ready_word(float shown, bool hidden);
