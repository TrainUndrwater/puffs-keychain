// draw_anim.h: an animated drawing's GIF made into the camera player's frames (owner OK'd "Build animated drawings on
// Puffs, as in this mockup?", 23 Dec 4:18 PM). The draw task's: low priority, yielding between rows. Each frame is
// decoded a row at a time (gif_logic.h) and written as it is, dir/NN.idx (clip8_logic.h, 29 Dec: no JPEG to make, none
// to unpack each time round). Frame 0 is also made a JPEG, the drawing's still. A GIF that isn't 464 px, or needs a
// canvas, is JPEGs as before (dir/NN.jpg, as nest.c's stills). A "done" file (when, frames, ms a frame, the .idx frames'
// side or 0) says it's whole. Nothing whole is held: about 170 KB of PSRAM while a JPEG is made (the still, then let
// go), about 25 KB for the other frames (a GIF that needs a canvas: 430 KB more, or it stops).
#pragma once
#define DRAW_ANIM_GIF "src.gif"   // the GIF itself, kept beside its frames in the Gallery: what an email carries
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int frames, gap_ms, w, h;   // frames written; the GIF's own ms a frame (the first's)
    int ms;                      // how long it took
    unsigned psram_low_kb;       // PSRAM's free low point while it ran
    int read_ms, enc_ms, write_ms, yield_ms;   // where the time went (the rest is the GIF decode)
    int first_ms;                // frame 0 on the card, from the start
    int first_cb_ms;             // the first hook's own time (showing the still), not counted in the others
    const char *why;             // why it stopped short ("" when every frame went)
    bool canvas;                 // it stopped because it needs a canvas (draw_anim_stream holds none)
} draw_anim_t;

// gif_path -> dir/00.jpg ... and still_path (frame 0). true: at least frame 0 is written (the rest may be short: why).
// first (or NULL): called once frame 0 is on the card, before the rest are made (24 Dec: the drawing is shown as its
// still at once and moves when its frames are all there; it waited for all nine, 84 s for the fox on 23 Dec)
typedef void (*draw_anim_first_fn)(void *arg);
bool draw_anim_convert(const char *gif_path, const char *dir, const char *still_path, draw_anim_t *out,
                       draw_anim_first_fn first, void *arg);
// The same from the GIF as it comes in (29 Dec: 7.6-9.7 s of making frames began only once all of it was here). read: the
// next bytes, waiting for them; 0: no more. What came before a cut plays. a->canvas: convert it from its file instead
bool draw_anim_stream(size_t (*read)(void *rctx, uint8_t *buf, size_t n), void *rctx, const char *dir, const char *still_path,
                      draw_anim_t *out, draw_anim_first_fn first, void *arg);
// dir's frames and done file gone, then dir (only the names this writes)
void draw_anim_remove(const char *dir);
