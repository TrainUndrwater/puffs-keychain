// A drawing as home (29 Dec): made once, when it's chosen, into a face's file the sprites player shows as any face
// (home_drawing_logic.h), so rest, Messages, the talking bar, the camera and a restart need nothing of their own. The
// folder has a leading dot: no list of faces shows it. A still's goes when the next is made. A moving one's stays while the
// drawing is in the Gallery (the switcher's card plays it too, 29 Dec): made once, behind everything else (home_drawing_tick)
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
// The picker's worker: drawing id's file, made now if it isn't there. px: its picture when it's in hand (GALLERY_GLASS
// square), else NULL. name: what sprites_set_pal takes (a moving one's, when that is there already)
bool home_drawing_make(uint32_t id, const uint16_t *px, char *name, size_t n);
// ... its moving file. stop: asked before each frame, true: let go, to be made another time
typedef enum { HD_STOPPED = -1, HD_NOT, HD_MADE } hd_made_t;   // HD_NOT: it doesn't move, or there's no room
hd_made_t home_drawing_make_moving(uint32_t id, char *name, size_t n, bool (*stop)(void));
bool home_drawing_moves(uint32_t id, char *name, size_t n);   // that file is there
bool home_drawing_wait(void);                // Puffs is choosing a face, talking, drawing or playing a clip: not now
void home_drawing_due(void);                 // a drawing's frames are all there: its file is made when Puffs is left alone
void home_drawing_tick(void);                // the main loop
void home_drawing_forget(uint32_t id);        // the drawing was deleted: its files for home go (never the one home shows; that goes with the next tidy)
bool home_drawing_there(const char *name);   // the drawing it was made from is still in the Gallery
