// music_logic: the Music app's rules with no LVGL in them, so the host tests can
// compile and check them (tests/host/test_music.py).
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// The page a released swipe lands on: rest = where the flick would come to rest
// (ui_drag_project of the strip's x: 0, -466, ...); the nearest page, at most one
// page from where the swipe started.
int music_page_after(float rest, int start_page);

// Repeat cycles off -> all -> one -> off.
const char *music_repeat_next(const char *cur);

// A finger x px into a track w px wide -> volume 0..100.
int music_slider_value(int x, int w);

// Speakers (multi-select): may this room's tick come off? Never the last one ticked
// (the bridge pauses it instead).
bool music_untick_allowed(bool ticked, int ticked_count);

// The grey line under a Recent title: "Album · 3 min ago", "Playlist · Favorite".
#include <stddef.h>
void music_order_selected(const bool *selected, int n, int *order);
int music_playing_index(const bool *playing, int n);
int music_pick_playing(const bool *playing, const bool *leads, const bool *selected, int n);
bool music_home_is_music(const char *state, int64_t paused_ms);
// when the chosen group paused: set once at the first "paused", cleared only by "playing". A failed
// poll or a "stopped" in between doesn't start the 5 minutes over (12 Dec 9:47 PM)
int64_t music_paused_since(int64_t since, const char *prev, const char *state, int64_t now);
bool music_home_open(const char *state, const char *transport, bool other_playing, bool snoozed, const char **why);
// "Music as home" snoozed by leaving Music yourself (12 Dec 9:47 PM: "can't be swiped away"),
// until something new plays: other music (another playlist, album, station or room), or music
// again after it stopped or paused
typedef struct { bool on, quiet; char what[112]; } music_snooze_t;
void music_snooze_start(music_snooze_t *z, bool playing, const char *what);
bool music_snooze_update(music_snooze_t *z, bool playing, const char *what);   // true: lifted now
bool music_keep_on_close(size_t largest_free, size_t pair);
int music_pc_slot(const int *kind, const int64_t *used, int cap, int n, int keep);
uint32_t music_pic_key(const char *s);
// Covers kept as the JPEGs they came as, in one fixed block (no heap churn): the newest overwrite the
// oldest. 9 covers were fetched 204 times on 20 Dec: each open of Music asked for them all again.
#define MUSIC_RING_ENTS 24
typedef struct {
    uint8_t *buf;
    int cap, head, next;
    struct { uint32_t key; int n, at, len; } e[MUSIC_RING_ENTS];   // len 0: free
} music_ring_t;
void music_ring_put(music_ring_t *r, uint32_t key, int n, const uint8_t *d, int len);
const uint8_t *music_ring_get(const music_ring_t *r, uint32_t key, int n, int *len);   // NULL: not kept
// an RGB565 square sn x sn shrunk (or grown) to dn x dn, bilinear, once (the cover's fallback size)
void music_scale565(const uint16_t *src, int sn, uint16_t *dst, int dn);
// The Volume panel folding into (or out of) Controls' volume pill: t 0 = the full panel, 1000 = the
// pill. Its list is hidden the whole way (no per-child blending); the backdrop shows for the first
// half (*bands), then it's a plain rounded rect of the backdrop's colour, fading over the last 30%.
void music_vp_fold(int t, bool *bands, int *panel_opa);
int music_lerp(int a, int b, int t);   // a..b by t/1000
void music_rec_line(char *out, size_t n, const char *kind, const char *room, const char *ago);

// The gradient bands (need bytes) only when PSRAM keeps floor bytes free after them; otherwise a
// flat colour (owner's card, 13 Dec: Music opening by itself left 15 KB free)
bool music_bands_fit(size_t free_total, size_t need, size_t floor);
// three 0xRRGGBB colours averaged into one
uint32_t music_mix3(uint32_t a, uint32_t b, uint32_t c);
uint32_t music_region_avg(const uint16_t *px, int n, int x0, int x1, int y0, int y1, int pct);
void music_grad_tile(uint32_t left, uint32_t right, uint16_t *dst, int w, int h);
void music_band_tile(uint32_t left, uint32_t right, uint32_t bot, uint16_t *dst, int w, int rows,
                     int band_y, int band_h, int h, int start_y);
enum { MG_WAIT, MG_VERTICAL, MG_VOLUME, MG_CLOSE, MG_PAGE, MG_IGNORE, MG_RING };
#define MG_EDGE_PX 40
int music_vol_gesture(int dx, int dy, bool vp_open, bool on_row, int x0);
int music_vol_drag(int v_start, int dx, int track_w);
// the slider's curve: half its travel for 0-20%, half for 20-100% (pos, vol 0..100)
int music_pos_to_vol(int pos);
int music_vol_to_pos(int vol);
// the same curve's shape scaled to a cap (owner, 15 Dec: Sonos capped at 25%): the full travel is
// 0..cap, the knee at cap/5; a volume above the cap (set in the Sonos app) sits at the end
int music_pos_to_vol_cap(int pos, int cap);
int music_vol_to_pos_cap(int vol, int cap);
// the chat card's progress line: pos of dur (ms) on a w px track, 0..w
int music_progress_px(long long pos_ms, long long dur_ms, int w);
// what was said ("the dance party playlist", "living room") against a name: how many of its words the name has,
// 0..100, 101 when it is the name exactly. Filler ("the", "playlist") doesn't count unless it is all there is
#define MUSIC_MATCH_OK 60
int music_match(const char *said, const char *name);

// ---- the volume ring around the round glass on Now playing: 270 degrees, open at the bottom (over the page
// dots), centre 233,233. Its travel runs clockwise from the lower left (135 degrees, LVGL's angles: 0 at 3 o'clock,
// y down) over the top to the lower right (45). A "sweep" is tenths of a degree along it: 0..2700 on the ring,
// 2700..3599 the gap at the bottom.
#define RING_CX       233
#define RING_CY       233
#define RING_R        218     // the middle of its track
#define RING_W        8       // at rest
#define RING_W_HELD   16      // a finger on it, or the buttons stepping
#define RING_START    135     // degrees: where 0 sits
#define RING_SPAN     2700    // tenths
#define RING_HIT_IN   192     // a touch this far out from the centre or more is on the ring
#define RING_GAP_PAD  50      // tenths past each end of the ring that still count as the ring
#define RING_MOVE_PX  12      // a finger moves this far before the ring decides (a touch alone is never volume)
#define RING_TOP_BAND 140     // a press above this y that goes mostly down is the pull home, never the ring
#define RING_ALONG    1.5     // a ring drag: this many times more along the ring than across it
// Now playing under the ring (no grab bar: the ring is the top edge). Every piece keeps NP_RING_CLEAR px or more
// inside the ring's inner edge with a finger on it (RING_R - RING_W_HELD / 2), the room chip at its widest too.
#define NP_RING_CLEAR 12
#define NP_ART_Y      122     // the cover's centre (ART_N wide, music.c)
#define NP_TITLE_Y    214
#define NP_SUB_Y      244
#define NP_CHIP_Y     276     // the room chip, under the artist
#define NP_CHIP_H     30
#define NP_CHIP_MAX_W 300     // longer names are cut with "..."; the "+ N" always shows
#define NP_CTRL_Y     334     // previous / play / next
#define NP_PLAY_D     68
#define NP_SIDE_D     56
#define NP_SIDE_DX    86
int music_ring_sweep(int x, int y);                 // a point's sweep, 0..3599
bool music_ring_hit(int x, int y);                  // a press there is on the ring (not the gap, not the middle)
// once the finger has moved 10 px from a press on the ring: along it (MG_RING) or across it (MG_IGNORE: a page
// swipe at the sides, the pull down at the top, as anywhere else); MG_WAIT till then
int music_ring_gesture(int x0, int y0, int dx, int dy);
int music_ring_dsweep(int from, int to);            // the short way round, -1799..1800
int music_ring_move(int pos_start, int dsweep);     // the ring's travel (0..100) moved by a finger's sweep
int music_ring_point(int pos, int *x, int *y);      // where travel pos sits on the ring's track; returns degrees
// the side buttons in Music: one press, one step of the group's volume; louder stops at the limit (one set
// louder in the Sonos app is left alone), quieter goes to 0 at least
#define MUSIC_BTN_STEP 2
int music_btn_vol(int cur, int dir, int cap);
// a room picker card's lines: "Kitchen + 2" and "Playing · up to 45%" (n: speakers in the group)
void music_pick_lines(const char *name, int n, bool playing, int cap, char *main, size_t mn, char *sub, size_t sn);
