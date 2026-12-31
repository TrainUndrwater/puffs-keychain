// Hi-fi character sprites, streamed from the microSD card.
//
// tools/sprites_to_sd.py turns a sheet exported from the avatar page into
// /sdcard/puffs/sprites/<set>/<state>.bin. When those files exist, the
// avatar shows them instead of the simple drawn critter, and LVGL draws the
// rings, bubbles, badge, rain and text on top.
#pragma once
#include <stdbool.h>
#include "lvgl.h"
#include "face_pace_logic.h"

typedef enum {
    // the six rows a pal has (9 Dec). Older 12-row sets still play:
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
bool sprites_face_refresh(void);   // LVGL task: the refresh under way draws a home-face frame (from its REFR_START on)
bool sprites_guest_refresh(void);  // LVGL task: the refresh under way draws the Pals sheet's preview frame (27 Dec, TE hold)
bool sprites_face_frame_waiting(void);   // LVGL task, at REFR_START: this refresh will draw a home-face frame (voicechat's strip joins it)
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
// While on (a reply is being shown), idle is replaced by the pal's gesture
// one-shots in turn (never the same twice running); off: back to idle.
// Stamp an edge ring (ring_px wide) and a black bottom band (band_px tall)
// into every frame. Cheaper than LVGL objects over the animating image.
// Pals: folders under /sdcard/puffs/sprites/. The choice is saved in NVS.
bool sprites_pal_present(const char *pal);   // its idle row is on the card, same size
const char *sprites_pal(void);
bool sprites_pal_fits(const char *pal);      // room to switch to it now (another size needs new frames)
bool sprites_set_pal(const char *pal);       // switch now and remember
// The same with nothing read from the card and nothing written to flash (31 Dec, home_picker.c: a zoom starts with it): w, h:
// its frames' size, already read. sprites_save_pal remembers it, once nothing moves
bool sprites_set_pal_known(const char *pal, int w, int h);
bool sprites_size_fits(int w, int h);        // room to switch to frames of this size now
void sprites_save_pal(void);                 // LVGL's task (a flash write: no PSRAM stack); nothing owed: nothing done
void sprites_log_loops_for(int ms);   // a "face" command: loops, late frames, restart read logged this long
bool sprites_preview_pal(const char *pal);      // switch now, not remembered (no NVS write): nav.c "face <name>"
const char *sprites_saved_pal(void);         // the owner's saved face (the one shown when none was shown unsaved)
// A drawing on home (home_drawing.h, 29 Dec) is a face to the player: a folder with a leading dot, so no list of faces has
// it. NVS "pal" stays the last real face (what a missing drawing falls back to), "draw" has the drawing
static inline bool sprites_is_drawing(const char *pal) { return pal && pal[0] == '.'; }
const char *sprites_face(void);              // the last real face chosen, also while a drawing is on home
bool sprites_fallback_pal(char *out, size_t n);   // Ollie, else the first face on the card by name; false: none
uint8_t *sprites_load_still(const char *pal, int *w, int *h);   // first idle frame, PSRAM; heap_caps_free it
bool sprites_measure(const char *pal, int *w, int *h, int box[4]);   // the art's box (x0, y0, x1, y1) in its frame, no big buffer
bool sprites_measure_look(const char *pal, int *w, int *h, int box[4], uint32_t *tint);   // and its lit pixels' mean colour (as voicechat_face.c still_look)
// the same still a few rows at a time, for a card with no room for all of it (PSRAM, under 5 KB): full rows, black where nothing is
typedef struct sprites_rows sprites_rows_t;
sprites_rows_t *sprites_rows_open(const char *pal, int *w, int *h);
bool sprites_rows_next(sprites_rows_t *r, uint16_t *into, int n);
void sprites_rows_close(sprites_rows_t *r);
size_t sprites_card_read(int fd, uint8_t *dst, size_t n, bool (*stop)(void *), void *ctx);   // a whole file, from its start; not LVGL's task. stop: asked before each 8 KB
bool sprites_face_settling(void);   // a picked face is on its way or just shown: card-heavy work (a still's bake) waits
uint16_t *sprites_load_preview(const char *pal, int *side);   // <pal>/preview.bin, a square RGB565 still
bool sprites_load_preview_into(const char *pal, uint16_t *into, size_t cap, int *side);   // the same into a buffer of cap bytes
bool sprites_save_preview(const char *pal, const uint16_t *px, int side);
void sprites_set_ring2(bool on, uint32_t rgb, int inset, int width);   // status ring, stamped too
void sprites_set_overlay(bool on, uint32_t rgb, int ring_px, int band_px);

// a Wi-Fi file transfer is running: the pal pauses so the card is free
enum { HOLD_SYNC = 32 };

// ---- push-to-talk voice overlay (milestone 5)
void sprites_set_voice(bool on);   // listening starts: its buzz, once
void sprites_mic_glyph_render(uint16_t *rgb, uint8_t *alpha, int size, float scale);   // white mic, clear around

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
#define SPRITES_HOLD_CALL 8192  // a call short of room (live.c): the face holds its frame till the call is up (27 Dec)
// Messages or the drawer moving or over home (nav.c, 27 Dec evening): the face holds its last frame outright, not even a
// new face's first frame or home's frame back after the Faces guest; lapses 20 s after its last set (sheet_hold_logic.h)
#define SPRITES_HOLD_SHEET 16384
uint32_t sprites_home_frames(void);   // home face frames shown so far (nav.c's "face held" per Messages motion)
void sprites_call_room(bool on);   // on: the face's read-ahead lets its blocks go (next pass) and isn't made again till off
bool sprites_ra_kept(void);        // the read-ahead still has its blocks

// Wi-Fi pal upload: close the open sprite file (call while held), and reload
// the pal's files after its folder was replaced.
bool sprites_release_files(int timeout_ms);
void sprites_reload(void);
void sprites_lend_stills(bool on);
// The full-screen camera player covers everything (cam_alert.c player mode): on, the player task lets
// the pal's frame buffers, stage, row spans and quick-ask stills go (PSRAM); off, it builds them again
// (~30-55 ms from the card). Never waits: safe with the display lock held. No room on the way back:
// the pal waits and retries, perf note "playermode_rebuild_fail".
void sprites_release_frames(bool on);   // the camera player's own hold: sprites_release_frames_for(SPR_LEND_CAMERA, on)
// Who has the pal's frames lent (26 Dec): each holder its own bit, so one giving back never brings them back under
// another (the Gallery grow had no room: the face came back under Gallery when a clip closed). Back when none holds.
#define SPR_LEND_CAMERA   1u   // the camera player (cam_alert.c)
#define SPR_LEND_GALLERY  2u   // the Gallery panel on top (nav.c panel_opened .. gallery_hidden)
#define SPR_LEND_GVIEW    4u   // a Gallery picture open full screen (gallery.c)
#define SPR_LEND_DRAWER   8u   // the Apps drawer's wiggle (nav.c)
#define SPR_LEND_MUSIC   16u   // the Music panel on top (nav.c panel_opened .. pal_uncover / Music closed)
#define SPR_LEND_OTA     32u   // an install fetching while Puffs rests (ota.c pull_task, 26 Dec)
#define SPR_LEND_ICONS   64u   // the drawer's icons, only when PSRAM had no room for them (icons_inflate.c, 27 Dec)
void sprites_release_frames_for(unsigned who, bool on);
void sprites_in_sight(void);   // an app over home is being pulled or slid away: its cover hold no longer means covered (31 Dec)
unsigned sprites_lent_to(void);   // the holders now (0: the pal has its frames, or is getting them back)
bool sprites_frames_released(void);
// A camera alert's still (27 Dec, cam_alert_make_room_still): the face stops on the frame it shows and lends only its
// other frame block (a free one for bigbuf_get). false: it can't (one buffer for both, a block smaller than need, the
// pal not playing or already let go): make the whole room. off: the face takes its block back and moves again
bool sprites_lend_one(bool on, size_t need);
int sprites_one_state(void);   // 1: lent; -1: the player task said no; 0: not yet (or not asked)
unsigned sprites_bounce_internal(void);   // bytes of internal RAM its card-read buffer holds now (0 or 8 KB)
// Pals switcher (17 Dec): the player plays another pal's idle
// row into `img` with its own two frame buffers (no new PSRAM) while home is covered. `first` runs
// once, with the display lock held, before the first frame shows (to fit the picture). Call from the
// LVGL thread; NULL stops it, and the player then puts home's own frame back. A pal of another frame
// size isn't played (its still stays).
void sprites_guest(const char *pal, lv_obj_t *img, void (*first)(const lv_image_dsc_t *d));   // the Pals picker borrows the quick-ask stills' PSRAM
// The picker on home (home_picker.c, 29 Dec): the same player, but img draws the frames itself (its source is the frame
// on now), so a face of any size plays; box: the part of the frame that changed (NULL: all). Display lock held for all
void sprites_guest_drawn(const char *pal, lv_obj_t *img, void (*box)(const face_box_t *b));
void sprites_guest_freeze(bool on);   // held on the frame it shows (a finger on the card); off, or another guest: on again
bool sprites_guest_over(void);        // no guest, home's own frame back in its buffers, a chosen face's first one shown
