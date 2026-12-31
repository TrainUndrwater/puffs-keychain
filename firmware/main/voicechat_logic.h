// Voice chat (beta), the maths with no LVGL in it (voicechat.c draws; tests/host/test_voicechat.py
// compiles this file and runs it). Spec: voice-strip-kit/build-spec.md, the playground "Puffs voice
// message playground" (owner approved 19 Dec 10:05 AM). All coordinates are the 466 px round screen.
//
// The strip: VC_PILLS rounded pills across the whole dark pill, newest on the right, one new pill every VC_STEP_MS, sliding
// left smoothly in between (frac). A pill is VC_PILL_W wide and VC_PILL_W + VC_PILL_MAXH * level
// tall, centred on y VC_Y. Quiet pills are dots at half strength; the left VC_FADE_PX fade out.
// The fold: on send, the pills close up (pitch 9 -> 5, 5 -> 3 px wide, up to 67 -> 28 tall) inside
// a blue bubble that grows in around them and lands on the newest message in Messages.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The strip fills the glass bar end to end (22 Dec, a photo of a call: the waveform should span the whole
// screen). Since the 84 px glass (27 Dec): x 84..318 inside the bar (51..415), clear of the 68 px Stop (339): 26
// pills at the same pitch, the newest at 314, the oldest at 89. A fresh strip is all quiet dots, never half-empty.
#define VC_PILLS      26
#define VC_HIST       (VC_PILLS + 1)   // one more than shown: the newest slides in from the right
#define VC_PITCH      9
#define VC_MID_X      233              // the screen's middle (the pill and the folded voice message are centred on it)
#define VC_RIGHT      314.0f           // the newest pill's centre at rest; sliding in it ends at 322, clear of Stop (339)
#define VC_X0         (VC_RIGHT - (VC_PILLS - 1) * VC_PITCH)   // 89: the oldest shown pill's centre x at rest
#define VC_Y          354              // the strip's centre line (the buttons', 27 Dec)
#define VC_PILL_W     4                // thinner, clearer gaps (owner's reference, 3:23 PM)
#define VC_PILL_MAXH  46               // 4 + 46: a 50 px tallest bar (27 Dec; 48 since 19 Dec 3:37 PM)
#define VC_STEP_MS    85               // one pill per step
#define VC_FADE_PX    15               // the left end: the oldest softens as it slides out (was 50: it read as empty)
#define VC_QUIET      0.05f            // under this a pill is a quiet dot (half strength)

// The band the strip draws in (the only part of the screen that changes while you talk)
#define VC_BAND_X     80               // 80..326: the oldest sliding out (81) and the newest sliding in (322), clear of Stop (339)
#define VC_BAND_Y     326              // 326..382: the 50 px bar round y 354 and its edge (53 tall until 27 Dec)
#define VC_BAND_W     246              // 246 x 56 x 3 = 41 KB of PSRAM (was 290 x 53: 46 KB)
#define VC_BAND_H     56

// The folded bubble (your voice message in Messages): the chat's blue bubble, 18 px side pads and
// 11 px top and bottom, round ends; inside it the 24 newest pills at pitch 5, 3 px wide, up to 28 tall. Its own
// count, not the strip's: the bubble keeps its width; the fold starts from the strip's 24 newest, which sit
// centred on 233 (VC_RIGHT - 23 * 4.5), so it starts where they are
#define VC_WAVE_PILLS 24
#define VC_FOLD_PITCH 5
#define VC_FOLD_PILL_W 3
#define VC_FOLD_MAXH  25               // 3 + 25: 28 px at full voice
#define VC_WAVE_W     ((VC_WAVE_PILLS - 1) * VC_FOLD_PITCH + VC_FOLD_PILL_W)   // 118
#define VC_WAVE_H     (VC_FOLD_PILL_W + VC_FOLD_MAXH)                    // 28
#define VC_BUB_PAD_X  18
#define VC_BUB_PAD_Y  11
#define VC_BUB_H      (VC_WAVE_H + 2 * VC_BUB_PAD_Y)                     // 50
#define VC_FOLD_IMG_W 252              // the moving picture: the widest the bubble gets (247) and its edge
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
void vc_wave_from_strip(const vc_strip_t *s, uint8_t out[VC_WAVE_PILLS]);   // the 24 newest levels

// Pixels. A capsule (a segment x0,y0..x1,y1 grown by r) of colour col at alpha, anti-aliased.
// With a (RGB565A8): drawn over what's there (non-premultiplied). Without: over black, opaque.
void vc_capsule(uint16_t *rgb, uint8_t *a, int w, int h, float x0, float y0, float x1, float y1,
                float r, uint16_t col, float alpha);
// The pills of a level row into a picture: n pills at pitch, centred on cx, cy
void vc_pills(uint16_t *rgb, uint8_t *a, int w, int h, const uint8_t *lv, int n, float cx, float cy,
              float pitch, float pw, float maxh, uint16_t col);
// A smaller copy (area average); the pal's stills, made once per pal
void vc_downscale565(const uint16_t *src, int stride, int sw, int sh, uint16_t *dst, int dw, int dh);   // stride: px

// The talking bar over Messages, looked at every tick: away from the moment Messages starts down (it would show on home,
// 21 Dec) until Messages is all the way up again, then back. Before 29 Dec it was hidden once and never came back: a
// pull that sprang back in a call left Messages with neither the bar nor the mic till the call ended.
// going: the bar is sliding off for good (VC_LEAVE), so once away it stays away.
bool vc_bar_away(bool away, bool in_chat, bool leaving, bool all_up, bool going);

// The idle pause: may the 60 a second tick stop? Off (all taken down), or on with nothing moving:
// no record screen or fold, no turn, no mic held or follow-up window, no hands-free pulse, and
// the pal's stills made (or not makeable now). Anything that starts again calls voicechat_wake().
bool vc_can_pause(bool on, bool phase_idle, bool talk_busy, bool listen_raw, bool handsfree,
                  bool pal_talking, bool pal_settled);
// The moving pal (voicechat_pal.c, ~367 KB of PSRAM) only while it can be seen (22 Dec: PSRAM fell to 95 KB in a call
// with a drawing): the record screen from home, its pal shown, nothing full screen over it (a camera alert or a drawing).
// Never over Messages (a call is there: no pal at all). In a call, never while a drawing is made either.
bool vc_pal_live_due(bool rec, bool in_chat, bool have_pal, bool shown, bool covered, bool call, bool drawing);
// The bar on home over a playing face (27 Dec: "talkbar 1" took the face loop from 7.6 s to 10-15 s): the strip's own
// 60 a second redraws (each a refresh of its 246x56 glass between face frames) starved the card. While face frames came
// in the last VC_FACE_SYNC_MS, the strip went with the face's frames (vc_wave_face_step below since the evening); over
// Messages or a still face, at the tick as before. face_seen_ms: the last refresh that drew a face frame (0: never).
#define VC_FACE_SYNC_MS 250
bool vc_strip_face_sync(bool on_home, int64_t now_ms, int64_t face_seen_ms);
// Smooth again over a face (27 Dec: the waveform had become less smooth: ~15 a second with
// the face frames). Since talkbar-te the bar's glass is a stored copy and face frames skip its middle, so a refresh of
// the waveform's band alone is a row copy plus the pills (no capture, no blur, nothing under it drawn: ui_frost_covers).
// While face frames come the band gets its own refreshes again, at most VC_STRIP_FACE_HZ a second (60: every LVGL
// refresh, ~50 a second with its 20 ms period; 30: the fallback), folded into a face frame's refresh when one is
// waiting or due within VC_WAVE_GUARD_MS (its TE wait isn't pushed back), never waiting on a late one longer than
// VC_WAVE_FOLD_MAX_MS.
#ifndef VC_STRIP_FACE_HZ
#define VC_STRIP_FACE_HZ 60
#endif
#define VC_FACE_FRAME_MS    66
#define VC_WAVE_GUARD_MS    8
#define VC_WAVE_FOLD_MAX_MS 24
typedef enum { VC_WAVE_WAIT, VC_WAVE_NOW, VC_WAVE_FOLD } vc_wave_t;
// last_ms: the band last drawn; face_ms: the last face frame's refresh (0: never); fold_ms: when it was put on the next
// face frame (0: not); face_waiting: a face frame's refresh is asked for (sprites_face_frame_waiting)
vc_wave_t vc_wave_face_step(int64_t now_ms, int64_t last_ms, int64_t face_ms, int64_t fold_ms, bool face_waiting, int hz);
// The pills' box in the band (VC_BAND_W x VC_BAND_H, inclusive), anti-aliased edge included: only that is refreshed
// (with the last one's). r[4] = x1, y1, x2, y2; false: nothing shown.
bool vc_strip_rect(const uint8_t *hist, float frac, int r[4]);

// ---- v2 (owner 19 Dec 10:32 AM: "do it all")
// One frame's rows without the black at both ends (the sprites' packed rows): per row u16 first x,
// u16 count, that many RGB565 pixels. Returns the bytes written (out holds at most h*4 + w*h*2).
size_t vc_pack_rows(const uint16_t *px, int w, int h, uint8_t *out);
// Back into a w x h picture, black outside the spans. false: the data doesn't fit the picture.
bool vc_unpack_rows(const uint8_t *in, size_t len, uint16_t *px, int w, int h);

// The face's pal scale (256 = its own frames): want_w wide, never bigger than its frames, and its own
// frames as they are when that's within 15% (no scaling at all: the cheapest picture to draw)
int vc_face_scale(int pal_w, int want_w);
// where the face's top goes: a pal's at pal_top; a scene (wider than any pal, over VC_SCENE_MIN_W px of art) stands on the
// screen's bottom edge, its art's foot at scene_bottom once scaled (scale: 256 = its own size)
int vc_face_top(int pal_w, int pal_h, int scale, int pal_top, int scene_bottom);
// a scene's size: VCF_SCENE_W wide whatever its frames (a pal keeps vc_face_scale)
#define VC_FULL_SCENE_W 400   // a face lit wider than this (only a 466 px frame can be) is shown at its own size
#define VC_SCENE_MIN_W 350   // art wider than this is a scene; creature's art is 341 px and stays a pal (23 Dec audit: 340 made it a scene)
int vc_face_scale_for(int pal_w, int pal_want, int scene_want);

// Face profiles (owner, 23 Dec 5:57 PM: "every face needs its own profile ... positioning, scale, height and width"):
// one line a face in the card's puffs/face-profiles.txt (from the Mac's ~/.config/puffs/face-profiles.txt),
//   <face> [grow=P] [width=W] [top=Y] [bottom=Y] [dx=N] [start=F]      # comment
// grow: P% of the automatic size, its foot where the automatic one is; width: the art's width on the screen;
// top / bottom: the art's top or foot on the screen; dx: px right of the centre line. Unset: automatic.
// The face's place and its clock cut-out both come from these numbers (voicechat_face.c).
typedef struct { int scale, top, dx; } vc_place_t;   // scale: 256 = its own size; top: the art's top on the screen
// the line for face (no line: false); out gets the words after the name
bool vc_profile_line(const char *text, const char *face, char *out, size_t n);
// start=N (27 Dec): the first frame of the loop that moves (tools/face_start.py); a picked face starts playing there.
// 0 when unset or out of 0..frames-1.
int vc_profile_start(const char *line, int frames);
// where the art goes: pw x ph of lit art; line: the profile's words (NULL or "": automatic)
vc_place_t vc_place(int pw, int ph, const char *line, int pal_w_want, int pal_top, int scene_w, int scene_bottom);
// lit, as the home face measures it (the converter's black backdrop is not)
static inline bool vc_lit565(uint16_t c) { return (c >> 11) > 3 || ((c >> 5) & 63) > 7 || (c & 31) > 3; }
// one row of a frame, x0.. x0+n-1 (the rest is black): the lit box's left and right, every other pixel (even x),
// as the home face measured whole stills
void vc_box_row(const uint16_t *px, int x0, int n, int *bx0, int *bx1);
// which frame a still is made from: the middle of the loop (a face may fade in from an empty first frame)
int vc_still_frame(int frames);
// the face at boot after freeze restarts in a row: 0 as saved, 1 the built-in set, 2 none from the card
int vc_boot_face_mode(int freezes_in_a_row);

// ---- the pal in a circle (owner 19 Dec 11:18 AM: "Puffs' guy needs to be in a circle"). Made once per pal.
// The pal's black backdrop (dark pixels joined to the picture's edge) is see-through: a 0, the pal 255.
// stack holds w*h entries.
void vc_bg_mask(const uint16_t *px, int w, int h, uint8_t *a, uint32_t *stack);

// (The frosted glass moved to ui_frost_logic.c, 27 Dec: half size, kept across strips.)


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

// The send / stop button's own tap (owner, 21 Dec 1:44 PM: "a few taps of the stop icon ... for it to actually
// stop"): a release inside the button's hit box (half its side, about the centre) that moved less than
// VC_TAP_SLOP from where it landed counts, whatever LVGL made of a small slide (a scroll or a drag eats its click)
#define VC_TAP_SLOP 24
bool vc_tap_counts(int x0, int y0, int x1, int y1, int cx, int cy, int half);

// In a call, whose voice the strip shows (owner, 21 Dec 2:09 PM: "no waveform when I'm talking"): OpenAI's track
// sends sound all the time, silence too, so "playing" alone meant Puffs always; Puffs only while it's audible
#define VC_PUFFS_AUDIBLE_DB -55.0f
bool vc_puffs_speaks(bool playing, float puffs_db);
