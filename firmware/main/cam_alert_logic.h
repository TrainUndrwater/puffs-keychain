// Camera alerts full screen (owner, 17 Dec 10:32 PM): the pure rules, compiled on the host too.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CAM_ALERT_MS      30000   // on screen this long, then it slides into the alert stack
#define CAM_ALERT_WAIT_MS 5000    // a picture that can't be shown by then becomes only the card
#define CAM_ALERT_PX      352     // the clip's frames: the still's size (owner, 18 Dec 9:02 PM, "The event's clip, smooth")
#define CAM_STILL_PX      352     // the alert's one sharp picture (puffs_cameras STILL_PX; owner 18 Dec 5:21 PM, camera-still-live.png)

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
// the bridge for an alert (main.c), quiet hours off with no checks. wifi_off_rest (the battery-test
// switch REST_WIFI_OFF) treats the Z's like the dot.
typedef enum { CAM_WIFI_ON, CAM_WIFI_OFF, CAM_WIFI_CHECK } cam_wifi_t;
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
