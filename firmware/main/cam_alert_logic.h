// Camera alerts full screen (owner, 17 Dec 10:32 PM): the pure rules, compiled on the host too.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CAM_ALERT_MS      30000   // on screen this long, then it slides into the alert stack
#define CAM_WORDS_Y (-64)         // the words pill's bottom, from the screen's bottom: its corners clear the round edge (was -44)
#define CAM_STILL_WAIT_MS 30000   // a live alert waits this long for its picture before it's only the card (19 Dec)
#define CAM_ALERT_WAIT_MS 5000    // a picture that can't be shown by then becomes only the card
#define CAM_ALERT_PX      464     // the clip's frames fill the round screen (owner, 19 Dec 9:27 AM: back to full screen; a multiple of 16)
#define CAM_STILL_PX      352     // the alert's one sharp picture (puffs_cameras STILL_PX; owner 18 Dec 5:21 PM, camera-still-live.png)
// PSRAM for a clip's two frame buffers (19 Dec): the full 464 px pair (2 x 430 KB) only while
// CAMPLAY_FLOOR stays free after it and one block holds a buffer; short of that, the 352 px pair
// (clips saved before 19 Dec still play; a 464 px clip then keeps its still), or nothing.
#define CAMPLAY_FLOOR (300 * 1024)   // as PAL_SWITCH_FLOOR and BANDS_FLOOR
static inline bool camplay_fits(size_t free_now, size_t largest, int side, int bufs)
{
    size_t one = (size_t)side * side * 2 + 16;
    return largest >= one && free_now >= one * bufs + CAMPLAY_FLOOR;
}

// The CAM_STILL_PX still enlarged to CAM_ALERT_PX (bilinear). It reads ahead of where it writes, so the still may sit
// in the last CAM_STILL_AT.. pixels of out itself: decoded there and enlarged in place, no second picture
// Tell Puffs on a video (owner 20 Dec 6:19 PM): the frame on screen shrinks into its card in Messages. v 0: full
// screen, 1: the card's picture (cx, cy: its middle). The square's side and corner:
int cam_fold_at(float v, int cx, int cy, int *x, int *y);
// ...and its picture: the CAM_STILL_PX copy made side px square, into out (stride CAM_ALERT_PX). Nearest: it's moving.
void cam_fold_px(uint16_t *out, const uint16_t *still, int side);
void cam_fold_row(uint16_t *d, int x0, int x1, int y, const uint16_t *sheet, const uint16_t *still, int vx, int vy, int side);
#define CAM_STILL_AT (CAM_ALERT_PX * CAM_ALERT_PX - CAM_STILL_PX * CAM_STILL_PX)
void cam_still_into(uint16_t *out, const uint16_t *px);

// Full screen only on a plain, awake home: never over Music, a chat, an app, an ask, or a dark
// or dozing screen (cam_alert_pending decides whether to wake it first).
bool cam_alert_may_show(bool awake, bool home, bool busy, bool music, bool panel);
// A camera alert that arrived while the screen was dark or dozing (owner, 18 Dec 7:06 AM):
// it wakes the screen and shows, plugged in or on battery (owner, 18 Dec 8:47 AM; with Wi-Fi off
// while resting the alert comes from the 5-minute check, main.c). If the screen didn't wake, on
// battery it still shows if you wake it within CAM_ALERT_LATE_MS; older, only the card.
#define CAM_ALERT_LATE_MS 300000
typedef enum { CAM_WAIT, CAM_TRY, CAM_DROP, CAM_WAKE } cam_pending_t;
cam_pending_t cam_alert_pending(bool awake, bool on_battery, bool wake_asked, int64_t age_ms);
// Quiet hours, 9:30 PM to 7 AM local (owner, 18 Dec 8:58 AM: no screen wake at night; 8:59 AM:
// from 9:30 PM, Wi-Fi off on battery): a camera alert only goes into the stack, with no wake, no
// full screen and no pill. A clock not yet set (no SNTP) counts as night. In minutes past midnight.
#define CAM_QUIET_FROM (21 * 60 + 30)
#define CAM_QUIET_TO   (7 * 60)
bool cam_quiet_hours(bool clock_set, int hour, int min);
// Wi-Fi while the screen rests (owner, 18 Dec 8:59 AM, "save battery"): plugged in or awake, on;
// on battery the Z's on (alerts come at once), the green dot off but up every 5 minutes to ask
// the bridge for an alert (main.c), quiet hours off but up once an hour, for battery.log and a waiting build only
// (owner, 20 Dec 10:59 PM; until then nothing from 9:30 PM to 7 AM). wifi_off_rest (the battery-test
// switch REST_WIFI_OFF) treats the Z's like the dot.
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
