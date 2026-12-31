// gallery.h: the Gallery app (22 Dec, approved mockup). Every drawing made by voice is
// kept on the SD card under /puffs/gallery: <id>.jpg, <id>.json (its name and time) and <id>.thm, a 155 px RGB565
// thumbnail made ONCE when it's saved (never scaled per frame). Drawings from before the app are brought in the
// first time it opens, their thumbnails made as they first come into view. The app: a sheet from the drawer, 3
// square tiles across with no gaps, newest first; a tap dips the tile, ticks, and opens it full screen, where a
// swipe sideways goes to the next or previous one and a tap or a swipe up comes back.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lvgl.h"

void gallery_build(lv_obj_t *panel);   // once, on first open (display lock held)
void gallery_freed(void);   // closed and its panel deleted: what pointed into it is forgotten (nav.c apps_free)
void gallery_early(void);              // a finger landed on its tile in the drawer: the first page's thumbnails are read, for the
                                       // slide's picture; given back by itself if no tap comes of it (display lock held, in the touch's event)
void gallery_shown(void);              // every open (display lock held)
void gallery_call_room(void);          // a call is starting (any task): the thumbnails read ahead go, the ones on the glass stay;
                                       // over an open drawing: all of them, its neighbours and its second frame too
uint32_t gallery_drawing_id(void);     // which drawing is full screen (display lock held), 0: none
bool gallery_drawing_up(void);         // a drawing is full screen, not on its way back to its tile (display lock held)
// the shared glass mic over it (home_mic.c; display lock held): which drawing is full screen and still (0: none, or one
// on its way somewhere), a touch that began on the mic, and whether it moved the drawing (no tap then)
unsigned gallery_rest_id(void);
void gallery_view_touch(lv_event_t *e);
bool gallery_dragged(void);
void gallery_tick(void);               // ~10x a second while the Gallery is up (display lock held): a moving drawing
                                       // stands still for a call or a question, and plays again after it
void gallery_hidden(void);             // closed: every picture goes back to PSRAM (display lock held)
// draw.c's task, a drawing just saved at jpg_path (any task but LVGL's, no lock): copied into the gallery with its
// name, and its thumbnail made. Its number in the Gallery (an animated one's frames go in a<number>/ beside it), 0: no SD
// card, or no room
uint32_t gallery_add(const char *jpg_path, const char *name);
// draw.c's task: drawing id's frames are whole beside it (a<id>/): its tile gets the badge, and it loops when opened
void gallery_mark_anim(uint32_t id);
bool gallery_test_open(void);   // the screen pass: the newest drawing, grown full screen as a tap does (display lock held)
bool gallery_test_open_kind(bool moving);   // ...the newest of that kind (the talk practice, gallery_talk.c)
void gallery_test_close(void);
bool gallery_test_push(const char *what);   // ... a push's menu, on a made-up drawing only (display lock held)
bool gallery_back(void);        // the side button: the push's menu goes, if it's up (any task)
bool gallery_sample(bool on);   // the talk practice's two made-up drawings in the Gallery, alone, then gone (any task but LVGL's, no lock)
// Pictures by email (25 Dec): the Mac fetches the one asked for (sync.c, /api/pictures). Any task but LVGL's
struct cJSON;
struct cJSON *gallery_list(int most);   // {"pictures": newest first [{id, name, ago, anim}], "seen": id, "seen_ago": seconds}
bool gallery_file(uint32_t id, bool gif, char *path, size_t n);   // its JPEG, or an animated one's GIF; false: not on the card
void gallery_seen(uint32_t id, bool open);   // looked at full screen (open: still up): "send this" means it (in a call over a
                                             // drawing: that one till the call is over, or until this names another)
// The drawing this talk is about: the one it began over, then the one a change made of it. 0: this talk began elsewhere.
// It goes on from Messages for GALLERY_TALK_ON_S after a change (a new press there means the same drawing)
uint32_t gallery_call_drawing(void);
void gallery_call_becomes(uint32_t id);   // a change landed: the newest is "this" (any task)
// Choosing one for home (home_picker.c, 29 Dec). Any task but LVGL's
void gallery_thumb_path(uint32_t id, char *p, size_t n);
void gallery_card_path(uint32_t id, char *p, size_t n);        // its still for the switcher (home_picker.c makes it); goes with the drawing
int gallery_ids(uint32_t *ids, int most);                      // newest first; how many
bool gallery_name(uint32_t id, char *out, size_t n, bool *anim);   // false: not listed
uint16_t *gallery_picture(uint32_t id);                        // decoded, GALLERY_GLASS square (PSRAM, bigbuf_put it); NULL: no room, no file
