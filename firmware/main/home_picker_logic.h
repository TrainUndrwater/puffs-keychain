// Choosing a face from home (home_picker.c, 29 Dec): the parts with no screen in them. Host-tested
// (tests/host/test_home_picker.py).
//
// The card is home itself, drawn smaller: hp_draw makes home's picture (the clock, the face in front of it, both at
// home's own places) at any size, so at 256 it is home's picture and at HP_K the card.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HP_HOLD_MS   230   // a finger still on plain home this long: from here a push is looked for (press_force.h), or it goes on resting
#define HP_TAP_MS    300   // let go by then, it's a tap; later it's nothing
#define HP_STILL_PX  3     // ... and still means: under this since it was last looked at, HP_LOOK_MS ago. A slow pull is under
                           // way before its first 8 px: looked at again instead
#define HP_LOOK_MS   (HP_HOLD_MS - HP_READY_MS)
// A hold that isn't one (29 Dec: opened again, Puffs carried in the hand): a gripping thumb lies at the
// edge, and a hand that carries moves the case. Refused, it does nothing at all
#define HP_EDGE_PX   40
#define HP_CASE_MG   250   // the most the case may move from where it was as the finger landed. A FIRST value, no real hold measured yet
typedef enum { HP_FINE, HP_AT_EDGE, HP_CARRIED } hp_why_t;
hp_why_t hp_refuse(int x0, int y0, int mg);   // where it landed; mg -1: not known
#define HP_MOVE_PX   8     // moved this far first: a pull or a swipe, as before
#define HP_READY_MS  160   // where it was this far in is what "still" is measured from
#define HP_K         174   // the card's size, of 256: 68 % of home (29 Dec: a little larger and higher)
#define HP_CX        233   // the card's middle on the glass
#define HP_CY        232
#define HP_PITCH     340   // from one card's middle to the next
#define HP_R         158   // the card's radius (233 * HP_K / 256)
#define HP_BOX       (2 * HP_R + 2)   // a card's still: its square
#define HP_RING      2     // the ring's width
#define HP_BAKE_ROWS 64               // hp_bake_rows' piece, at least
#define HP_RING_COL  0x7BEF           // RGB565, a light grey

// the face as home places it (voicechat_logic.h vc_place), over its frame's pixels
typedef struct {
    const uint16_t *px;       // the frame on now, RGB565 (NULL: no face yet)
    int w, h;                 // its size; rows are w pixels
    int cx, y0;               // the art's middle column and top row in the frame
    int scale;                // of 256
    int top, dx;              // the art's top on home; px right of the middle
    bool over;                // a drawing: it fills home and the clock stands whole on top of it
    int first;                // the frame's row px begins with (hp_bake_rows; else 0)
} hp_face_t;
typedef struct { int x1, y1, x2, y2; } hp_rect_t;   // both ends in it
// home's clock: its ink (one byte a pixel, rows of w), at x, y on home, its grey from row y0 to y1
typedef struct {
    const uint8_t *a;         // NULL: no time yet
    int w, h, x, y, y0, y1;
    uint32_t top, bot;        // 0xRRGGBB
    const uint8_t *shade;     // over a drawing: the soft shadow round the digits (hp_shade_make); NULL: none
} hp_clock_t;
// The shadow, home's top HP_SHADE_H * 4 rows at a quarter of the size, 0 to HP_SHADE_MAX of 256 (made once a minute)
#define HP_SHADE_W   118
#define HP_SHADE_H   64
#define HP_SHADE_MAX 144
void hp_shade_make(const hp_clock_t *c, uint8_t *out, uint8_t *tmp);   // both HP_SHADE_W * HP_SHADE_H
// home's clock over a drawing that is on the glass already (voicechat_face.c): the shadow, then the digits, clip only
void hp_over(uint16_t *dst, int stride, int bx, int by, hp_rect_t clip, const hp_clock_t *c);

// home's picture as a disc of k/256 its size with its middle at (cx, cy), into dst (dst's first pixel is bx, by on the
// glass; stride in pixels), clip only. Outside the disc nothing is written. ring: 0..256, how much of the ring shows.
// smooth: four pixels averaged (at rest); else the nearest one (while it moves)
void hp_draw(uint16_t *dst, int stride, int bx, int by, hp_rect_t clip, const hp_face_t *f, const hp_clock_t *c, int cx, int cy,
             int k, int ring, bool smooth);
// A card's still, made once and kept on the SD card beside its face (31 Dec: a neighbour's circle was empty until its whole frame was
// read, up to 0.25 s): the face at the card's size with no clock and no edge yet, and where it cuts the clock. hp_finish puts today's
// minute and the edge on: the same pixels as hp_draw's card.
// Made from the frame a few rows at a time (a whole one, up to 424 KB, had no room beside three cards). buf: hp_bake_need rows of f->w.
// next: the frame's next n rows, in order. card: HP_BOX square, black; cut: HP_BOX. false: the rows ended early
#define HP_NO_CUT    466
typedef bool (*hp_rows_t)(void *ctx, uint16_t *into, int n);
int hp_bake_need(const hp_face_t *f);
bool hp_bake_rows(uint16_t *card, int16_t *cut, const hp_face_t *f, uint16_t *buf, int rows, hp_rows_t next, void *ctx);
void hp_finish(uint16_t *card, const int16_t *cut, bool over, const hp_clock_t *c);
// The file: this, then its rows, each only what's lit. The numbers its look is made of come first, so a face is placed without its
// frames; those it was drawn with say whether it still fits (a new profile, a new set, another firmware's card)
#define HP_KEPT_VER  (1000 + HP_K)    // +1000: hp_bake_rows, hp_finish or the file changed
typedef struct {
    char magic[4];                    // "PCRD"
    uint16_t ver, w, h;               // the frame's size
    int16_t box[4], cx, y0, scale, top, dx;
    uint32_t tint, of, bytes;         // its mean colour; the face's file's bytes; the rows' bytes after this
    int16_t cut[HP_BOX];
} hp_kept_t;
size_t hp_pack(const uint16_t *card, uint8_t *out);   // the rows' bytes; out NULL: only how many
bool hp_unpack(uint16_t *card, const uint8_t *in, size_t n);   // in: anywhere, or the last n bytes of card itself
// the same from home's picture made ready (hp_draw at 256: 466 square, black outside the disc): one copy, no face to cut and
// no clock to mix, so the zoom keeps up. The nearest pixel
void hp_zoom(uint16_t *dst, int stride, int bx, int by, hp_rect_t clip, const uint16_t *home, int cx, int cy, int k, int ring);
// the same from the card's own still (HP_BOX square, k from HP_K up; 31 Dec): the zoom begins with the tap, on what the card shows.
// The still's own ring is left out, the pixels inside it reach to the edge. smooth: once it stands
void hp_zoom_card(uint16_t *dst, int stride, int bx, int by, hp_rect_t clip, const uint16_t *card, int cx, int cy, int k, int ring, bool smooth);
#define HP_GONE_K 206   // from this size on no neighbour is on the glass (hp_pitch)
// a card with nothing in it yet
void hp_draw_empty(uint16_t *dst, int stride, int bx, int by, hp_rect_t clip, int cx, int cy, int k);
// a ready card (HP_BOX square, its middle in the middle) at (cx, cy)
void hp_blit(uint16_t *dst, int stride, int bx, int by, hp_rect_t clip, const uint16_t *card, int cx, int cy);
// the part of the glass a changed box [x0, x1) x [y0, y1) of the frame covers on the card, 2 px over all round
hp_rect_t hp_box(const hp_face_t *f, int x0, int y0, int x1, int y1, int cx, int cy, int k);

// a finger on plain home
typedef enum { HP_WAIT, HP_OPEN, HP_OFF } hp_hold_t;
hp_hold_t hp_hold(int ms_down, int dx, int dy, int drift, bool allowed);   // drift: px since the last look;   // HP_OFF: not this press any more
// a finger on the open picker. down: in it; the let-go: -1, 0, +1 the card to go to, HP_PICK: a tap on the middle card
#define HP_PICK 9
int hp_let_go(int go, int moved, int x0, int y0);   // go: ui_drag_release's (+1: the finger went right); moved: px, sideways
// The magnet: the row follows the finger, but holds on to the middle. Only the cards' place, not the finger's
float hp_magnet(float x);            // the finger's way from the middle -> the row's
float hp_magnet_back(float place);   // ... and the finger's that gives this place (a moving row caught: no jump)
int hp_rest(float place, float v_px_ms);   // let go here at this speed: -1, 0, +1, the card it comes to rest on (one at most)
// where the neighbours stand while home shrinks to the card or grows back (k of 256)
int hp_pitch(int k);
// the switch above the cards: Faces, Gallery
#define HP_SW_X 125
#define HP_SW_Y 19
#define HP_SW_W 216
#define HP_SW_H 48
int hp_next(int i, int by, int n);   // round the list
