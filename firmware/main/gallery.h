// gallery.h: the Gallery app (owner, 22 Dec 5:40 PM, approved mockup: "Ship it"). Every drawing made by voice is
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
void gallery_shown(void);              // every open (display lock held)
void gallery_hidden(void);             // closed: every picture goes back to PSRAM (display lock held)
// draw.c's task, a drawing just saved at jpg_path (any task but LVGL's, no lock): copied into the gallery with its
// name, and its thumbnail made. Its number in the Gallery (an animated one's frames go in a<number>/ beside it), 0: no SD
// card, or no room
uint32_t gallery_add(const char *jpg_path, const char *name);
// draw.c's task: drawing id's frames are whole beside it (a<id>/): its tile gets the badge, and it loops when opened
void gallery_mark_anim(uint32_t id);
bool gallery_test_open(void);   // the screen pass: the newest drawing, grown full screen as a tap does (display lock held)
void gallery_test_close(void);
// Pictures by email (25 Dec): the Mac fetches the one asked for (sync.c, /api/pictures). Any task but LVGL's
struct cJSON;
struct cJSON *gallery_list(int most);   // {"pictures": newest first [{id, name, ago, anim}], "seen": id, "seen_ago": seconds}
bool gallery_file(uint32_t id, bool gif, char *path, size_t n);   // its JPEG, or an animated one's GIF; false: not on the card
void gallery_seen(uint32_t id, bool open);   // looked at full screen (open: still up): "send this" means it
