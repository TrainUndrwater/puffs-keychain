// Camera clips that play (owner OK'd camera-surfaces.png, 18 Dec 8:30 AM): the wake-up
// full screen, the newest camera card in the alert stack and the camera card in Messages
// all play the event's 10 frames (0.4 s apart, as the Mac grabbed them) instead of one still.
// Since 18 Dec 9:02 PM (owner: "The event's clip, smooth"): 25 frames, 0.1 s apart, at the still's
// size, saved to the SD card when the alert arrives; opening it plays them once over the still.
//
// One clip plays at a time, the last one started. Its frames come from the Mac one at a
// time (watch.c's worker), into two buffers: one on screen, one filling. Nothing is kept
// for the whole clip, so a 288 px clip costs two frames (330 KB) while it plays, and a
// card's 72 px clip 20 KB. Deleting the image stops it and frees both.
#pragma once
#include "draw_logic.h"   // draw_row_fn
#include <stdbool.h>
#include "lvgl.h"

typedef enum { CAMPLAY_FULL, CAMPLAY_THUMB, CAMPLAY_STILL } camplay_size_t;   // STILL: the alert's one CAM_STILL_PX picture, shown and held (one buffer)
// watch.c's worker: a CAM_STILL_PX JPEG into px (CAM_STILL_PX squared RGB565); false if it isn't one
bool camplay_decode_still(const uint8_t *jpg, int len, uint16_t *px);
// the same still at full size, into a clip buffer (CAM_ALERT_PX squared, 16-byte aligned): no CAM_STILL_PX picture made
bool camplay_decode_still_full(const uint8_t *jpg, int len, uint16_t *px);
// Any square JPEG at least side px (a 1024 px drawing, draw.c) made side px square as it decodes (box filter, row by
// row: no full-size picture anywhere), into px (side squared RGB565, 16-byte aligned). The same decoder and lock
bool camplay_decode_scaled(const uint8_t *jpg, int len, uint16_t *px, int side);
// ...only its middle rows (side wide, rows high, stride side): the media bubble's centre crop, straight into its pixels
bool camplay_decode_crop(const uint8_t *jpg, int len, uint16_t *px, int side, int rows);
// The same, each kept row (side px, y from 0) handed to put as it's made: the media bubble's parts (draw.c), no
// whole picture in one block
bool camplay_decode_rows(const uint8_t *in, int len, int side, int rows, draw_row_fn put, void *ctx);
// the still's JPEG on the SD card (any task; own buffer): bytes read (0: not there), and saving it
int camplay_still_read(const char *id, uint8_t *buf, int cap);
bool camplay_still_save(const char *id, const uint8_t *jpg, int n);

// Display lock held. img keeps showing what it shows (restore, if not NULL) until the first
// frame lands. loops: how many times round before it holds still on the last frame (0 = until
// the image goes). Starting another clip puts the previous image back to its restore picture.
void camplay_start(lv_obj_t *img, const char *id, camplay_size_t size, const void *restore, int loops);
// Display lock held, just before camplay_start(.., CAMPLAY_FULL, ..): it plays no bigger than side (a Gallery drawing
// open at 352 px: its 464 px frames shrunk to it), from one buffer if two don't fit (camplay_bufs)
void camplay_cap_next(int side);
bool camplay_playing(const lv_obj_t *img);   // display lock held
// the clip's frame on screen now (side x side RGB565), or NULL: display lock held; valid until the next frame or a stop
const uint16_t *camplay_frame(const lv_obj_t *img, int *side);
// The full clip's two frame buffers, taken ahead (the camera player's slide in: the still is drawn into the second,
// no other picture is made). camplay_start(.., CAMPLAY_FULL, ..) uses them; NULL: no room (or a thumb is playing).
uint16_t *camplay_reserve(void);   // display lock held: px[1] (or px[0] with one buffer), CAM_ALERT_PX square
void camplay_adopt(uint16_t *px);  // display lock held: a clip buffer the caller made (it holds the still) is the first of the two, camplay's now
void camplay_unreserve(void);      // display lock held: back to PSRAM if no clip took them
// The frame on screen, handed over: the clip stops and its other buffer goes; the caller frees this one
uint16_t *camplay_unadopt(void);   // display lock held: the adopted buffer back, if camplay_start didn't take it
uint16_t *camplay_take_frame(lv_obj_t *img, int *side);   // display lock held
void camplay_stop(lv_obj_t *img);            // display lock held: img's clip stops and shows nothing (put your picture back)
// A thin bar under or over the clip: fill's width follows the frame on screen, out of track's
// (display lock held, after camplay_start; both must live as long as img does)
void camplay_set_bar(lv_obj_t *track, lv_obj_t *fill);
// The replay button: the frames it can make, built in the button style the clip's screen uses
// (a grey 56 px circle, or a 40 px dark badge over the clip). on_tap restarts its clip.
typedef void (*camplay_tap_cb_t)(lv_obj_t *button, void *ud);   // a checked tap (under 14 px of travel)
lv_obj_t *camplay_replay_button(lv_obj_t *parent, int size, uint32_t bg, lv_opa_t opa, camplay_tap_cb_t on_tap, void *ud);
void camplay_set_wake(void (*fn)(void));   // called when a clip starts: wake the fetching task
lv_obj_t *camplay_bar(lv_obj_t *parent, int w);
// An lv_arc round the clip: its indicator follows the frame on screen, 0 to 360 (display lock held, after camplay_start)
void camplay_set_ring(lv_obj_t *arc);   // the track (its fill is child 0)

// watch.c's worker: how long it may sleep before the next frame is due (ms, 500 if none),
// and fetching that frame when it is
int camplay_wait_ms(void);
void camplay_fetch(void);

void camplay_tick(void);   // main loop: a fetched frame goes on screen (takes the display lock)

// The SD card keeps each camera alert's JPEG frames (owner, 18 Dec 12:31 PM: "store them on the
// SD card ... expire after 48 hours"; a tap then plays at once, no wait on the Mac). watch.c's
// worker calls camplay_cache(id) for each camera alert it knows (cheap once done: it remembers),
// and camplay_cache_prune() now and then. Playback reads the card first, then the Mac.
#define CAMPLAY_KEEP_S (48 * 3600)
void camplay_cache(const char *id);
void camplay_set_yield(bool (*f)(void));   // asked before every frame it saves: true = stop here (carried on next time from there)
bool camplay_cached(const char *id);   // any task: its frames are on the card, so it plays smooth
void camplay_cache_prune(void);
bool camplay_newest_cached(char *out, size_t n);   // the newest whole clip on the card (the screen pass)
bool camplay_busy(void);
void camplay_progress(bool *passed_once, long long *since_frame_ms);   // cam_alert: played through once; since its last frame
// An animated drawing's clip ("g" + its 8-digit gallery number): frames in the gallery's a<number>/ folder, its own gap
// between frames (the "done" file's third number), played from the card only
bool camplay_gallery_clip(const char *id);
#define CAMPLAY_ANIM_BADGE_RGB 0xAF52DE
// its badge: a d px purple circle with a play mark, inset px in from parent's bottom right (display lock held)
lv_obj_t *camplay_anim_badge(lv_obj_t *parent, int d, int inset);   // a clip is playing (its frames come first)
#define CAMPLAY_AWAKE_PASSES 3   // a looping player keeps the screen on this many times round, then it may sleep
bool camplay_holds_awake(void);   // main.c's screen timeout: a clip is playing and may keep it awake
void camplay_cam_closed(void);   // the camera player closed: the JPEG decoder's tables go at the worker's next pass (28 Dec)
