// Voice chat (beta), the maths with no LVGL in it (voicechat.c draws; tests/host/test_voicechat.py
// compiles this file and runs it). Spec: voice-strip-kit/build-spec.md, the playground "Puffs voice
// message playground" (owner approved 19 Dec 10:05 AM). All coordinates are the 466 px round screen.
//
// The strip: VC_PILLS rounded pills, newest on the right, one new pill every VC_STEP_MS, sliding
// left smoothly in between (frac). A pill is VC_PILL_W wide and VC_PILL_W + VC_PILL_MAXH * level
// tall, centred on y VC_Y. Quiet pills are dots at half strength; the left VC_FADE_PX fade out.
// The fold: on send, the pills close up (pitch 9 -> 5, 5 -> 3 px wide, up to 67 -> 28 tall) inside
// a blue bubble that grows in around them and lands on the newest message in Messages.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VC_PILLS      28
#define VC_HIST       (VC_PILLS + 1)   // one more than shown: the newest slides in from the right
#define VC_PITCH      9
#define VC_X0         96               // the oldest shown pill's centre x at rest
#define VC_Y          362              // the strip's centre line
#define VC_PILL_W     4                // thinner, clearer gaps (owner's reference, 3:23 PM)
#define VC_PILL_MAXH  44               // 4 + 44: a 48 px tallest bar (owner 19 Dec 3:37 PM: ~20% taller)
#define VC_STEP_MS    85               // one pill per step
#define VC_FADE_PX    50               // the left end fades out over this
#define VC_QUIET      0.05f            // under this a pill is a quiet dot (half strength)
#define VC_RIGHT      (VC_X0 + (VC_PILLS - 1) * VC_PITCH)   // 339: the newest pill's centre at rest

// The band the strip draws in (the only part of the screen that changes while you talk)
#define VC_BAND_X     86
#define VC_BAND_Y     336              // (was 326..398: 72 px; 44 at 3:22 PM; 53 since 3:37 PM)
#define VC_BAND_W     264
#define VC_BAND_H     53

// The folded bubble (your voice message in Messages): the chat's blue bubble, 18 px side pads and
// 11 px top and bottom, round ends; inside it the 28 pills at pitch 5, 3 px wide, up to 28 tall
#define VC_FOLD_PITCH 5
#define VC_FOLD_PILL_W 3
#define VC_FOLD_MAXH  25               // 3 + 25: 28 px at full voice
#define VC_WAVE_W     ((VC_PILLS - 1) * VC_FOLD_PITCH + VC_FOLD_PILL_W)   // 138
#define VC_WAVE_H     (VC_FOLD_PILL_W + VC_FOLD_MAXH)                    // 28
#define VC_BUB_PAD_X  18
#define VC_BUB_PAD_Y  11
#define VC_BUB_H      (VC_WAVE_H + 2 * VC_BUB_PAD_Y)                     // 50
#define VC_FOLD_IMG_W 292              // the moving picture: the widest the bubble gets (283) and its edge
#define VC_FOLD_IMG_H 52               // the bubble (50) and its edge; the pills start 40 tall (was 72: 19 Dec memory audit)

typedef struct {
    uint8_t hist[VC_HIST];   // levels 0..255, oldest first, the newest last
    uint8_t peak;            // the loudest level fed since the last push
    int64_t next_ms;         // when the next pill is due
    // the level from your voice (owner photo, 19 Dec 12:53 PM: the bars were nearly all at full height):
    // the RMS of each 85 ms window in dBFS, placed between a tracked noise floor and speech level
    float pow_sum;           // mean-square power fed since the last push (vc_strip_feed_db)
    int pow_n;
    float floor_db, speech_db;   // the tracked noise floor and speech level (dBFS)
    uint8_t last;            // the previous pill, for a little easing
    // this recording, for one battery.log line at its end (tuning from the real mic, 3:22 PM)
    uint16_t n, n_voiced, n_hi, n_dot;   // windows; above the gate; above 80%; dots
    float sum_lvl, sum_db, max_db;       // levels (voiced); dBFS (voiced); the loudest window
    // a live call: Puffs' voice comes from its own sound, far louder than yours at the mic. Each keeps its own tracking
    uint8_t who;                         // 0 you, 1 Puffs
    float other_floor, other_speech;     // the one not speaking now
} vc_strip_t;

void vc_strip_reset(vc_strip_t *s, int64_t now_ms);
void vc_strip_who(vc_strip_t *s, int who);                  // whose sound comes next
void vc_strip_feed(vc_strip_t *s, float level01);           // a level (any rate): the pill takes the peak
int vc_strip_tick(vc_strip_t *s, int64_t now_ms);           // pushes the pills that are due; how many
float vc_strip_frac(const vc_strip_t *s, int64_t now_ms);   // 0 just pushed .. 1 the next one is due
float vc_level_from_dbfs(float db);                         // the voice arc's mapping: -60 dBFS 0 .. -42 1
// The strip's voice level: one RMS reading in dBFS (any rate, ~one per audio frame). At the push, the
// window's RMS is placed against the floor and the speech level (owner, 19 Dec 3:22 PM: "still a bit
// more intense than it needs to be", and the Claude app's own strip as the feel): near the floor a dot;
// up to the speech level a short bar, at most ~33%; stressed syllables 55-70%; ~12 dB over it 80%, and
// only past that toward full height. The speech level is a slow average of the voiced windows (quick in
// the first second, so a loud first word doesn't set it), the floor drops fast and rises slowly.
void vc_strip_feed_db(vc_strip_t *s, float dbfs);
float vc_strip_level(vc_strip_t *s, float window_db);       // one window's RMS -> 0..1, updating the tracking
#define VC_LVL_GATE_DB    6.0f    // above the floor before a pill rises off its dot
#define VC_LVL_SPEECH     0.33f   // the speech level's height
#define VC_LVL_OVER_DB    12.0f   // this far over the speech level: 80%
#define VC_LVL_SILENT_DB  -64.0f  // quieter than this is always silence
#define VC_LVL_SPAN_MIN   12.0f   // the speech level stays at least this far above the floor
float vc_pill_x(int i, float frac);                         // the centre x of hist[i]
bool vc_pill_shown(float x);                                // inside the strip's ends
float vc_pill_h(float level01, float w, float maxh);        // w + maxh * level
float vc_pill_alpha(float x, float level01);                // the left fade and the quiet dots
float vc_ease(float t);                                     // cubic in-out, t clamped to 0..1

// The fold at e (0: the strip, 1: the bubble whose centre is bx, by)
typedef struct { float cx, cy, pitch, pill_w, maxh, box_w, box_h, box_a; } vc_fold_t;
void vc_fold_at(float e, float bx, float by, vc_fold_t *f);
void vc_wave_from_strip(const vc_strip_t *s, uint8_t out[VC_PILLS]);   // the 28 newest levels

// Pixels. A capsule (a segment x0,y0..x1,y1 grown by r) of colour col at alpha, anti-aliased.
// With a (RGB565A8): drawn over what's there (non-premultiplied). Without: over black, opaque.
void vc_capsule(uint16_t *rgb, uint8_t *a, int w, int h, float x0, float y0, float x1, float y1,
                float r, uint16_t col, float alpha);
// The pills of a level row into a picture: n pills at pitch, centred on cx, cy
void vc_pills(uint16_t *rgb, uint8_t *a, int w, int h, const uint8_t *lv, int n, float cx, float cy,
              float pitch, float pw, float maxh, uint16_t col);
// A smaller copy (area average); the pal's stills, made once per pal
void vc_downscale565(const uint16_t *src, int stride, int sw, int sh, uint16_t *dst, int dw, int dh);   // stride: px

// The idle pause: may the 60 a second tick stop? Off (all taken down), or on with nothing moving:
// no record screen or fold, no turn, no mic held or follow-up window, no hands-free pulse, and
// the pal's stills made (or not makeable now). Anything that starts again calls voicechat_wake().
bool vc_can_pause(bool on, bool phase_idle, bool talk_busy, bool listen_raw, bool handsfree,
                  bool pal_talking, bool pal_settled);

// ---- v2 (owner 19 Dec 10:32 AM: "do it all")
// One frame's rows without the black at both ends (the sprites' packed rows): per row u16 first x,
// u16 count, that many RGB565 pixels. Returns the bytes written (out holds at most h*4 + w*h*2).
size_t vc_pack_rows(const uint16_t *px, int w, int h, uint8_t *out);
// Back into a w x h picture, black outside the spans. false: the data doesn't fit the picture.
bool vc_unpack_rows(const uint8_t *in, size_t len, uint16_t *px, int w, int h);

// The face's pal scale (256 = its own frames): want_w wide, never bigger than its frames, and its own
// frames as they are when that's within 15% (no scaling at all: the cheapest picture to draw)
int vc_face_scale(int pal_w, int want_w);

// ---- the pal in a circle (owner 19 Dec 11:18 AM: "Puffs' guy needs to be in a circle"). Made once per pal.
// The pal's black backdrop (dark pixels joined to the picture's edge) is see-through: a 0, the pal 255.
// stack holds w*h entries.
void vc_bg_mask(const uint16_t *px, int w, int h, uint8_t *a, uint32_t *stack);

// ---- frosted glass (Messages' mic, owner 19 Dec 3:15-3:16 PM: "frosted glass, like iOS ... a little less
// opaque"). In place on a w x h RGB565 rectangle (rows stride pixels apart): inside the circle of radius r
// round cx,cy (rectangle coordinates, may lie partly outside it), each pixel becomes a box blur of radius
// blur (two passes, its neighbours inside the rectangle) mixed with tint at tint_a/255. Outside the circle
// nothing changes. w and h at most 64. tmp holds 3*w*h uint16. Runs only when the area under the button is redrawn.
void vc_frost(uint16_t *px, int stride, int w, int h, int cx, int cy, int r, int blur,
              uint16_t tint, uint8_t tint_a, uint16_t *tmp);


// ---- the face's clock, drawn straight from the font's 4 bpp digits (owner photo, 19 Dec 2:22 PM: the
// clock had gone). It used to be an offscreen label pictured with a ~200 KB snapshot once a minute; when
// PSRAM was in pieces after the record screen and Messages, the picture failed and the clock stayed
// blank until home was shown again. Now its one buffer is made once, at the face's build, and each
// minute only rewrites it: nothing to fail.
typedef struct { uint32_t bitmap; uint16_t adv; uint8_t w, h; int8_t ox, oy; } vc_glyph_t;   // adv in px
// The text's width: advances plus letter_space between glyphs (as an LVGL label lays it out). Glyphs
// are '0'..'9' and ':' (g[0..10]); anything else is skipped.
int vc_clock_width(const char *text, const vc_glyph_t *g, int letter_space);
// Writes the text's alpha into a (aw x lh, cleared first) the way the label drew it: each glyph at the
// pen plus ox, its box's bottom (h + oy) above the baseline, the baseline lh - base rows down. bm is
// the font's packed 4 bpp bitmap. Returns the width, or 0 if it doesn't fit in aw.
int vc_clock_render(const char *text, const vc_glyph_t *g, const uint8_t *bm, int letter_space,
                    int lh, int base, uint8_t *a, int aw);

// The clock's digits at pct % of the font's size, straight from its 4 bpp glyphs into a (w x lh*pct/100,
// stride aw), each pixel the average of the font pixels it covers: no font-size copy needed. Returns w
// (0 if it doesn't fit aw).
int vc_clock_render_scaled(const char *text, const vc_glyph_t *g, const uint8_t *bm, int letter_space,
                           int lh, int base, int pct, uint8_t *a, int aw);


// The clock's grey stops with a touch of the pal's own colour (owner, 19 Dec 3:12 PM: "a slight color
// similarity between clock and avatar ... all pals"): the pal's mean colour, brought to the stop's own
// lightness, mixed in at up to VC_TINT_MIX, less the greyer the pal is. 0xRRGGBB in and out.
#define VC_TINT_MIX 0.14f
uint32_t vc_clock_tint(uint32_t stop, uint32_t pal);
