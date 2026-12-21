// Camera alerts, full screen (owner, 17 Dec 10:32 PM; mockup firmware/mockups/camera-alerts-v2.png):
// when a Google Home camera sees someone worth telling you about, the bridge says so at once
// (POST /api/show "camera <id>"). Awake, on any screen (19 Dec 8:50 AM; not mid-ask), it fills the screen for 30 s
// with Claude's line and a countdown ring, then slides up into the alert stack, where the card
// already waits. Tap: open it in Messages. Tell Puffs (18 Dec): Messages, listening about it,
// so the Mac remembers what you say it is. Swipe down: gone early. No sound, no buzz.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// From watch.c's worker (any task): the alert's camera name and line, and its picture
// Takes the picture: freed here.
// where = the second line (place, then Claude's words once ready), line = Google's words.
// px: CAM_STILL_PX square RGB565 in PSRAM, or NULL (words first, the square shimmers).
void cam_alert_offer(const char *id, const char *where, const char *line, uint16_t *px);
// The still and Claude's line for an alert already offered (owner, 18 Dec 5:21 PM): applied if
// it's on screen or waiting for the screen, else dropped. Takes the picture.
// side: px's, CAM_STILL_PX or CAM_ALERT_PX (watch_camera_still_full)
void cam_alert_update(const char *id, const char *where, const char *line, uint16_t *px, int side);
// The Cameras app's replay (tap a tile or a Today card): the same full screen over the app
void cam_alert_replay(const char *id, const char *where, const char *line, uint16_t *px);
// The one camera player (owner, 19 Dec 8:37 AM): an alert tapped in the stack or a still tapped in
// Messages opens this full screen over where you are; the clip plays once and holds. A tap closes it.
void cam_alert_play(const char *id, const char *where, const char *line, uint16_t *px, int side);
void cam_alert_tick(void);   // main loop, ~10x a second (takes the display lock)
bool cam_alert_showing(void);
bool cam_alert_tell(void);   // a talk press over the player: to Messages, listening (true: taken)
bool cam_quiet_now(void);   // 9:30 PM to 7 AM local, or the clock not set yet (cam_quiet_hours)
