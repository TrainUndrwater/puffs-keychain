// Camera alerts, full screen (17 Dec; mockup firmware/mockups/camera-alerts-v2.png):
// when a Google Home camera sees someone worth telling you about, the bridge says so at once
// (POST /api/show "camera <id>"). Awake, on any screen (19 Dec; not mid-ask), it fills the screen for 30 s
// with Claude's line and a countdown ring, then slides up into the alert stack, where the card
// already waits. Tap: open it in Messages. Tell Puffs (18 Dec): Messages, listening about it,
// so the Mac remembers what you say it is. Swipe down: gone early. No sound, no buzz.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

// From watch.c's worker (any task): the alert's camera name and line, and its picture
// Takes the picture: freed here.
// where = the second line (place, then Claude's words once ready), line = Google's words.
// px: CAM_STILL_PX square RGB565 in PSRAM, or NULL (words first, the square shimmers).
void cam_alert_offer(const char *id, const char *where, const char *line, uint16_t *px);
// The still and Claude's line for an alert already offered (18 Dec): applied if
// it's on screen or waiting for the screen, else dropped. Takes the picture.
// side: px's, CAM_STILL_PX or CAM_ALERT_PX (watch_camera_still_full)
void cam_alert_update(const char *id, const char *where, const char *line, uint16_t *px, int side);
// The Cameras app's replay (tap a tile or a Today card): the same full screen over the app
void cam_alert_replay(const char *id, const char *where, const char *line, uint16_t *px);
// The one camera player (19 Dec): an alert tapped in the stack or a still tapped in
// Messages opens this full screen over where you are; the clip plays once and holds. A tap closes it.
void cam_alert_play(const char *id, const char *where, const char *line, uint16_t *px, int side);
// A drawing (draw.c) full screen through the same player: its picture only (px: side squared, side CAM_ALERT_PX or
// CAM_STILL_PX, 16-byte aligned, taken), title in the pill, no clip, no Tell Puffs; an x, a tap or a swipe down closes it
void cam_alert_picture(const char *id, const char *title, uint16_t *px, int side);
// a place's map next (place_card.c, just before cam_alert_picture): its address, for the directions QR button; "": none
void cam_alert_place_dest(const char *addr);
// (A place card's map, place_card.c, the same with an id "p...": its title, the name and address, stays in the pill.)
// The same, for a new drawing's big reveal (owner OK'd the media bubble 22 Dec): it stays up, in a call too,
// till a tap or a swipe closes it (22 Dec), then Messages shows at the drawing (nav_chat_drawing_closed)
void cam_alert_reveal(const char *id, const char *title, uint16_t *px, int side);
// An animated drawing: call just before cam_alert_picture / cam_alert_reveal for that id; its clip (camplay_gallery_clip)
// loops over the picture once the player is up (NULL clip: none)
void cam_alert_set_anim(const char *id, const char *clip);
// its frames came after its still was shown (24 Dec: shown at frame 0): the player showing that drawing starts them
void cam_alert_anim_late(const char *id, const char *clip);
void cam_alert_place_credit(bool on);   // before cam_alert_picture: the next one is Mapbox's map, its makers named under the title
void cam_alert_close(void);   // display lock held: the player goes, as a swipe would (the screen test)
// Room for a drawing's full screen before it is decoded: on, what the player lets go once it lands goes now (the pal's
// frames, the Alerts face's pictures, the cards' pixels), kept for the player; off, given back if no player came
void cam_alert_make_room(bool on);
// The same for a camera alert's still alone (27 Dec): the face holds the frame it shows and lends only its other frame
// block (enough for a CAM_ALERT_PX picture). false: it can't, and the whole room was made as cam_alert_make_room(true).
// Given back by cam_alert_make_room(false), the 5 s rule or the player's own room. Wait for sprites_one_state()
bool cam_alert_make_room_still(size_t need);
// The same block borrowed whenever the face can lend it (28 Dec), room or not; false: nothing changed, ask the pool
bool cam_alert_borrow_still(size_t need);
// Puffs' own Google picture (nest.c, 27 Dec): as cam_alert_make_room(true), held while on; off starts the 5 s rule
void cam_alert_make_room_long(bool on);
bool cam_alert_waiting(void);   // one is on its way to the screen (the light dot stays up for it)
void cam_alert_tick(void);   // main loop, ~10x a second (takes the display lock)
bool cam_alert_showing(void);
bool cam_alert_tell(void);   // a talk press over the player: to Messages, listening (true: taken)
bool cam_quiet_now(void);   // 9:30 PM to 7 AM local, or the clock not set yet (cam_quiet_hours)
