// Hi-fi character sprites, streamed from the microSD card.
//
// tools/sprites_to_sd.py turns a sheet exported from the avatar page into
// /sdcard/puffs/sprites/<set>/<state>.bin. When those files exist, the
// avatar shows them instead of the simple drawn critter, and LVGL draws the
// rings, bubbles, badge, rain and text on top.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

typedef enum {
    // the six rows a pal has (owner, 9 Dec). Older 12-row sets still play:
    // thinking comes from their working.bin (the laptop), talking from idle.bin
    SPR_IDLE = 0, SPR_LISTENING, SPR_THINKING, SPR_TALKING, SPR_SLEEP,
    SPR_WAKE,   // plays once; idle if the card doesn't have it
    SPR_COUNT
} sprite_state_t;

// Checks the card for CONFIG_PUFFS_SPRITE_SET and starts the player task,
// which draws into `img` (an lv_image). Returns false if there are no sprites.
bool sprites_start(lv_obj_t *img);
void sprites_safe_mode(int mode);
bool sprites_face_note_take(char *out, size_t n, bool *failed);   // the last face switch (size, memory, or FAILED), once
bool sprites_pal_resizes(const char *pal);   // picking it changes the frame size (the picker frees its pictures first)
bool sprites_reading(void);   // a face read from the card is under way now
bool sprites_read_stats_take(unsigned *reads, unsigned *slowest_ms, unsigned *kb);   // the face's card reads since last asked (battery log)   // main.c, before avatar_init: 0 the saved face, 1 the built-in set, 2 none (vc_boot_face_mode)
bool sprites_active(void);
int sprites_frame_w(void);   // 320 or 466 (full-height sets)
void sprites_set_state(sprite_state_t st);
// Extra images (up to 2: the notetaker face, the critter under the chat) that show the same frames.
void sprites_pause(bool on);
// Hold the current frame while the UI animates (each caller uses its own bit),
// so card reads and frame unpacking don't compete with the slide.
void sprites_poke(void);   // its player: look now (the light dot polls slowly)
void sprites_hold(uint16_t bit, bool on);   // hold the current frame (card busy recording)
void sprites_set_mirror(lv_obj_t *img);
void sprites_clear_mirror(lv_obj_t *img);   // before img is deleted
// While the screen is in its 8-color Idle mode, the sleep state plays
// sleep8.bin (a dithered 8-color sleep loop) when the card has it.
void sprites_set_low_color(bool on);
// Light theme: pal video plays <state>-light.h264 (the pal on white) when the
// pal has it. Sleep and doze stay dark.
void sprites_set_light(bool on);
// While on (a reply is being shown), idle is replaced by the pal's gesture
// one-shots in turn (never the same twice running); off: back to idle.
// Stamp an edge ring (ring_px wide) and a black bottom band (band_px tall)
// into every frame. Cheaper than LVGL objects over the animating image.
// Pals: folders under /sdcard/puffs/sprites/. The choice is saved in NVS.
bool sprites_head_corner(int *x, int *y);   // top right of the pal's head on the screen (the Z's)
bool sprites_pal_present(const char *pal);   // its idle row is on the card, same size
const char *sprites_pal(void);
bool sprites_pal_fits(const char *pal);      // room to switch to it now (another size needs new frames)
bool sprites_set_pal(const char *pal);       // switch now and remember
uint8_t *sprites_load_still(const char *pal, int *w, int *h);   // first idle frame, PSRAM; heap_caps_free it
bool sprites_measure(const char *pal, int *w, int *h, int box[4]);   // the art's box (x0, y0, x1, y1) in its frame, no big buffer
uint16_t *sprites_load_preview(const char *pal, int *side);   // <pal>/preview.bin, a square RGB565 still
bool sprites_save_preview(const char *pal, const uint16_t *px, int side);
void sprites_set_ring2(bool on, uint32_t rgb, int inset, int width);   // status ring, stamped too
void sprites_set_overlay(bool on, uint32_t rgb, int ring_px, int band_px);

// a Wi-Fi file transfer is running: the pal pauses so the card is free
enum { HOLD_SYNC = 32 };

// ---- push-to-talk voice overlay (milestone 5)
// A purple arc along the top-right edge with radial white level bars inside
// its band, and a small mic badge. Stamped into each frame like the rings
// (an LVGL arc over the full-screen pal costs 80-120 ms a frame).
#define SPRITES_VOICE_RGB 0xBF5AF2   // system purple (iOS redesign 02; was 0xC98BE6)
void sprites_set_voice(bool on);
void sprites_voice_level(float level01);   // push one level sample (~10 per second)
// Draws the same overlay into an RGB565A8 region of the 466x466 screen (for
// the open chat, where the pal is hidden). ox, oy: the region's top-left on
// the screen. Clears the region first (alpha 0).
void sprites_mic_glyph_render(uint16_t *rgb, uint8_t *alpha, int size, float scale);   // white mic, clear around
void sprites_voice_render(uint16_t *rgb, uint8_t *alpha, int w, int h, int ox, int oy);
// The screen box the overlay occupies, for sizing that region.
#define SPRITES_VOICE_X 254
#define SPRITES_VOICE_Y 8
#define SPRITES_VOICE_W 206
#define SPRITES_VOICE_H 204

// Hold bit for a quick ask on home: while Wi-Fi uploads the question and
// waits for the answer, the card is left alone. The listening and thinking
// poses come from stills preloaded into PSRAM, and the voice bars animate by
// re-stamping the shown frame. Bits 8 and up never expire; while one is set
// the card read buffer (internal DMA RAM) is freed for Wi-Fi.
// (32 is HOLD_SYNC on main.)
#define SPRITES_HOLD_TALK 64
#define SPRITES_HOLD_CAM  1024  // the camera player sliding in or out: the pal below holds its frame
#define SPRITES_HOLD_SHOT 2048  // a screenshot is being read strip by strip: the face holds one frame (23 Dec: Santa came out sliced at the strip lines)
#define SPRITES_HOLD_NOTE 4096  // a voice note's dark screen (vnotes_app.c)
#define SPRITES_HOLD_PULL 512   // the Alerts pull from home (watch.c): the pal below holds its frame till it settles

// Wi-Fi pal upload: close the open sprite file (call while held), and reload
// the pal's files after its folder was replaced.
bool sprites_release_files(int timeout_ms);
void sprites_reload(void);
void sprites_lend_stills(bool on);
// The full-screen camera player covers everything (cam_alert.c player mode): on, the player task lets
// the pal's frame buffers, stage, row spans and quick-ask stills go (PSRAM); off, it builds them again
// (~30-55 ms from the card). Never waits: safe with the display lock held. No room on the way back:
// the pal waits and retries, perf note "playermode_rebuild_fail".
void sprites_release_frames(bool on);
bool sprites_frames_released(void);
unsigned sprites_bounce_internal(void);   // bytes of internal RAM its card-read buffer holds now (0 or 8 KB)
// Pals switcher (owner, 17 Dec 9:57 AM: "Animate the middle pal"): the player plays another pal's idle
// row into `img` with its own two frame buffers (no new PSRAM) while home is covered. `first` runs
// once, with the display lock held, before the first frame shows (to fit the picture). Call from the
// LVGL thread; NULL stops it, and the player then puts home's own frame back. A pal of another frame
// size isn't played (its still stays).
void sprites_guest(const char *pal, lv_obj_t *img, void (*first)(const lv_image_dsc_t *d));   // the Pals picker borrows the quick-ask stills' PSRAM
