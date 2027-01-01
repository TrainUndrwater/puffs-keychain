// The place card in Messages (22 Dec: a card about a location; the Mac makes it, with a plain card as fallback):
// the parts that need no screen (tests/host/test_place_card.py).
//
// The card's JSON, from the Mac (frame 'F', as the weather card; companion/puffs_place.py card()) or made here by Puffs'
// own show_place in a call with the Mac off (place_card_json):
//   {"place":1,"name":"Sample Tower","addr":"400 Cedar St, Sampton","drive":"12 min drive","hours":"Open till 9 PM",
//    "chips":["Landmark"],"map":"p0123456789"}
// "map" only when the Mac drew one (Apple Maps): Puffs fetches its two JPEGs from the bridge (GET /place/map?id=&s=card
// or full). Mac off: no "map", no "drive": the card is the name, the address and the chips (no strip).
// In a talk Puffs ran itself both come later, from Mapbox, once the talk is over (31 Dec; mapbox.c): they are never in the JSON.
//
// The look (the coordinator's spec, 22 Dec): a white Puffs bubble with its tail, MEDIA_BUBBLE_W wide; on top the map
// strip, PLACE_MAP_W x PLACE_MAP_H, its top corners the bubble's (baked into an alpha plane: no clip_corner), the pin
// drawn in by the Mac; a green pin badge over the strip's bottom-right (as the drawing's brush badge); then the name
// (semibold 24: the nearest font to 23 bold), "address · 12 min drive", the hours, and up to two chips.
// Read here without cJSON: its nodes would be small blocks in internal RAM.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PLACE_MAP_W   366     // MEDIA_BUBBLE_W: the card is a Puffs text bubble at its widest
#define PLACE_MAP_H   150
#define MAPS_CREDIT   "\xC2\xA9 Mapbox \xC2\xA9 OpenStreetMap"
#define PLACE_SRC_PX  736     // the Mac's card JPEG: the strip at 2x in the middle of a 736 square (puffs_place.py SIZES)
#define PLACE_JPG_MAX (192 * 1024)   // a map JPEG read from the bridge at most this big (they are 50-70 KB)
#define PLACE_ID_MAX  11      // "p" + 10 hex
#define PLACE_NAME_MAX  64
#define PLACE_ADDR_MAX  96
#define PLACE_SHORT_MAX 44    // drive, hours
#define PLACE_CHIP_MAX  28
#define PLACE_CHIPS     2
#define PLACE_C_BADGE   0x34C759   // the pin badge: Apple's green
#define PLACE_C_CHIP    0xEDEDF0
#define PLACE_C_SUB     0x6C6C70   // the address line on white: 5.2:1
#define PLACE_C_NOMAP   0xE5E5EA   // the strip while its picture comes (or when it can't)

typedef struct {
    char name[PLACE_NAME_MAX], addr[PLACE_ADDR_MAX], drive[PLACE_SHORT_MAX], hours[PLACE_SHORT_MAX];
    char chips[PLACE_CHIPS][PLACE_CHIP_MAX];
    int nchips;
    char map[PLACE_ID_MAX + 1];   // "" : no map (Mac off)
} place_t;

bool place_is_json(const char *json);                 // a place card's JSON ("place":1), not the weather's or Music's
bool place_parse(const char *json, place_t *p);       // false: not a place card, or no name and no address
bool place_id_ok(const char *id);                     // "p" (the Mac's) or "m" (Mapbox's, on the card: mapbox.c) + 10 lowercase hex: safe in a URL
// One JSON string field at the top level (unescaped; \u00XX kept if printable ASCII, else '?'); false if absent
bool place_json_str(const char *json, const char *key, char *out, size_t n);
int place_json_strs(const char *json, const char *key, char *out, size_t each, int most);   // an array of strings; the empty ones left out
// The address line: "400 Cedar St, Sampton · 12 min drive" (the middle dot is in Inter 21), or either alone
void place_sub_line(char *out, size_t n, const place_t *p);
void place_sub_words(char *out, size_t n, const char *addr, const char *drive);
void place_drive_words(char *out, size_t n, int min);   // "12 min drive", "1 hr 5 min drive", as the Mac writes it (puffs_place.py drive_words). "": not known
// The full screen's pill: "Sample Tower · 400 Cedar St, Sampton"
void place_title(char *out, size_t n, const place_t *p);
// Puffs' own show_place (a call with the Mac off): the card's JSON from the model's arguments, no map, no drive time.
// chips: up to PLACE_CHIPS strings (NULL ends early). false: it didn't fit or there's no name and no address
#define PLACE_CARD_JSON_MAX 512
bool place_card_json(char *out, size_t n, const char *name, const char *addr, const char *hours, const char *const *chips, int nchips);

// The strip's pixels (PSRAM on Puffs), in two parts so no block is big: the top r rows RGB565A8 (the bubble's corners
// as alpha), the rest plain RGB565. r: the bubble's corner radius
size_t place_top_bytes(int r);    // w x r x 3
size_t place_body_bytes(int r);   // w x (h - r) x 2
// How much of the strip's pixel x, y the bubble covers, 0..255 (4 x 4 samples): its two top corners of radius r
uint8_t place_corner_a(int x, int y, int r);
// the top part's alpha plane, made once per picture
void place_top_alpha(uint8_t *top, int r);
// row y of the strip (PLACE_MAP_W RGB565 pixels) into whichever part holds it
void place_put_row(uint8_t *top, uint8_t *body, int r, int y, const uint16_t *line);
// The same for a strip at a card's foot (the calendar card): its bottom r rows are the ones with the corners;
// foot: so many rows of the card below it (Mapbox's name stands at the map's own bottom edge: no corner cuts it)
#define PLACE_FOOT 14
void place_foot_alpha(uint8_t *top, int r, int foot);
void place_put_foot_row(uint8_t *top, uint8_t *body, int r, int y, const uint16_t *line);

// Directions on your phone (22 Dec): the full-screen map's button shows a QR code of Apple Maps'
// directions TO the place, its address only, percent-encoded. Never a start point, never home: there is no parameter
// for one. 0 when there's no address (then there's no button), or it didn't fit.
#define PLACE_DIR_URL_MAX (sizeof("https://maps.apple.com/?daddr=") + 3 * PLACE_ADDR_MAX)
size_t place_dir_url(char *out, size_t n, const char *addr);
// The code's layout: modules + a 2-module quiet zone each side, whole pixels each, as near target px as fits.
// The side in px (0: it can't be 2 px a module), and the module's px in *scale.
#define PLACE_QR_PX 259
int place_qr_side(int modules, int target, int *scale);
