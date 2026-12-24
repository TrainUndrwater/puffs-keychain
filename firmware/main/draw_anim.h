// draw_anim.h: an animated drawing's GIF made into the camera player's frames (owner OK'd "Build animated drawings on
// Puffs, as in this mockup?", 23 Dec 4:18 PM). The draw task's: low priority, yielding between rows. Each frame is
// decoded a row at a time (gif_logic.h) into the JPEG encoder (as nest.c's stills), written as dir/NN.jpg, numbered as
// camera clips are; frame 0 is also the drawing's still. A "done" file (when, frames, ms a frame) says it's whole.
// Nothing whole is held: about 170 KB of PSRAM while it runs (a GIF that needs a canvas: 430 KB more, or it stops).
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    int frames, gap_ms, w, h;   // frames written; the GIF's own ms a frame (the first's)
    int ms;                      // how long it took
    unsigned psram_low_kb;       // PSRAM's free low point while it ran
    int read_ms, enc_ms, write_ms, yield_ms;   // where the time went (the rest is the GIF decode)
    const char *why;             // why it stopped short ("" when every frame went)
} draw_anim_t;

// gif_path -> dir/00.jpg ... and still_path (frame 0). true: at least frame 0 is written (the rest may be short: why)
bool draw_anim_convert(const char *gif_path, const char *dir, const char *still_path, draw_anim_t *out);
// dir's frames and done file gone, then dir (only the names this writes)
void draw_anim_remove(const char *dir);
