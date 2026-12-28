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
enum { MG_WAIT, MG_VERTICAL, MG_VOLUME, MG_CLOSE, MG_PAGE, MG_IGNORE, MG_RING, MG_TURN };
#define MG_EDGE_PX 40
int music_vol_gesture(int dx, int dy, bool vp_open, bool on_row, int x0);
int music_vol_drag(int v_start, int dx, int track_w);
// A slider's row in the Volume panel: a drag within +-MG_ROW_DEG of sideways is that slider (27 Dec: steeper
// = the list scrolls; was 35)
#define MG_ROW_DEG 50
// The Volume panel's pull down (27 Dec: a swipe down on the volume screen goes back to the
// player): a gesture music_vol_gesture already called MG_VERTICAL that goes down, starts off the sliders (on_row
// false: a drag begun on a slider never closes the panel, 27 Dec) and in the title strip (y0 <
// MUSIC_VP_PULL_BAND) or with the list at its top, closes the panel to Now playing; anything else scrolls the list.
// It never changes a volume.
#define MUSIC_VP_PULL_BAND 70
bool music_vp_pull_closes(int g, int dy, int y0, int list_scroll_y, bool on_row);
// The dimmed volume screen the side buttons leave up (VG_BTN_MS): a swipe down (MG_VERTICAL, going down) takes it
// away at once and does nothing else (a second swipe goes home); never while a finger holds the ring.
bool music_vg_swipe_dismiss(bool vg_up, bool ring_held, int g, int dy);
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
#define RING_HIT_IN   164     // a touch this far out from the centre or more is on the ring (a wide band: easy to hit;
                              // the buttons inside it keep their taps, music.c ring_band)
#define RING_GAP_PAD  50      // tenths past each end of the ring that still count as the ring
// Now playing under the ring (no grab bar: the ring is the top edge). Every piece keeps NP_RING_CLEAR px or more
// inside the ring's inner edge with a finger on it (RING_R - RING_W_HELD / 2), the room chip at its widest too.
#define NP_RING_CLEAR 12
// Controls inside the same ring (no volume row: the ring is the volume), centred, NP_RING_CLEAR px or more inside it
#define CT_ROOM_Y      84      // "Office +4"
#define CT_ROOM_W      220
#define CT_PCT_Y       146     // the big percent while the ring is held
#define CT_TRANSPORT_Y 233     // previous / play / next, on the glass's centre line
#define CT_PLAY_D      104
#define CT_SIDE_D      72
#define CT_SIDE_DX     116
#define CT_SR_Y        334     // shuffle, repeat
#define CT_SR_D        60
#define CT_SR_DX       44
// The room chip above the cover (27 Dec: under the artist it was too easy to hit instead of play /
// pause): as high as NP_RING_CLEAR inside the held ring lets a NP_CHIP_MAX_W capsule sit, then the rest under it
#define NP_CHIP_Y     77      // the room chip's centre (top 62)
#define NP_CHIP_H     30
#define NP_CHIP_MAX_W 220     // longer names are cut with "..."; the "+ N" always shows
#define NP_ART_Y      170     // the cover's centre (ART_N wide, music.c): 8 px under the chip
#define NP_TITLE_Y    256
#define NP_SUB_Y      286
#define NP_CTRL_Y     340     // previous / play / next
#define NP_PLAY_D     68
#define NP_SIDE_D     56
#define NP_SIDE_DX    86
int music_ring_sweep(int x, int y);                 // a point's sweep, 0..3599
bool music_ring_hit(int x, int y);                  // a press there is on the ring (not the gap, not the middle)
// Hold to set the volume: a press on the ring that stays within RING_HOLD_SLOP px for RING_HOLD_MS is the hold
// (MG_RING: one click, the ring grows at the CURRENT volume); moving further first is an ordinary gesture
// (MG_IGNORE: the pull home, a page swipe); MG_WAIT till one or the other. A plain touch is never volume.
#define RING_HOLD_MS   300
#define RING_HOLD_SLOP 10
int music_ring_hold(int dx, int dy, int held_ms);
// Turning the ring (27 Dec: turning it at 3 and 9 o'clock collapsed the screen): a press in the band's outer
// part (RING_TURN_IN px or more from the centre) that moves RING_TURN_PX px within RING_TURN_DEG of the ring's tangent
// at the touch is the volume at once (MG_TURN, no hold); toward / away from the centre or at a slant it is the pull
// home or a page (MG_IGNORE); a still hold is MG_RING as ever. x0, y0: where the finger went down.
#define RING_TURN_IN  188
#define RING_TURN_PX  14
#define RING_TURN_DEG 30
int music_ring_gesture(int x0, int y0, int dx, int dy, int held_ms);
int music_ring_off_tangent(int x0, int y0, int dx, int dy);   // degrees off the ring's tangent at x0, y0: 0..90
// the volume screen's dim, copied: k32/32 of each RGB565 pixel kept (black over it at the rest)
void music_dim565_to(const uint16_t *src, uint16_t *dst, int n, int k32);
// the volume screen's number: its centre as high as the held ring's inner edge less NP_RING_CLEAR lets a box of
// half-width hw and height h sit (a thumb on the ring covers the middle), never above VG_NUM_Y_TOP
#define VG_NUM_Y_TOP 140
int music_vg_num_y(int hw, int h);
// the volume while held: v_begin moved by the finger's sweep since the hold (no jump to the finger), along the
// sliders' curve, 0..cap; a room already above its cap only goes down (left at v_begin till turned below it)
int music_ring_hold_vol(int v_begin, int dsweep, int cap);
int music_ring_dsweep(int from, int to);            // the short way round, -1799..1800
int music_ring_move(int pos_start, int dsweep);     // the ring's travel (0..100) moved by a finger's sweep
int music_ring_point(int pos, int *x, int *y);      // where travel pos sits on the ring's track; returns degrees
// the side buttons in Music: one press, one step of the group's volume; louder stops at the limit (one set
// louder in the Sonos app is left alone), quieter goes to 0 at least
#define MUSIC_BTN_STEP 2
int music_btn_vol(int cur, int dir, int cap);
// a room picker card's lines: "Kitchen + 2" and "Playing · up to 45%" (n: speakers in the group)
void music_pick_lines(const char *name, int n, bool playing, int cap, char *main, size_t mn, char *sub, size_t sn);
// The Speakers sheet's grey line for a room (27 Dec: the sheet replaced the Speakers page): its own music
// ("Playing · Apple Music") or "Idle" when it leads; "In this group" for a room in the group Puffs controls;
// "With <leader>" for a room in another group
void music_sheet_line(bool selected, const char *with, const char *line, char *out, size_t n);

// The volume ring's cached picture (music.c ring_cache_*): one run of it mixed into RGB565 pixels d as LVGL draws the
// two arcs, white over what's there: t[i] the track's coverage at opacity ot, then v[i] the volume's at ov. LVGL's
// own rules: an opacity at LV_OPA_MIN (2) or under draws nothing, under LV_OPA_MAX (253) it scales the coverage
// (LV_OPA_MIX2), and each pixel is lv_color_16_16_mix'ed, so the cached ring is the live ring's pixels.
void music_ring_mix(uint16_t *d, const uint8_t *t, const uint8_t *v, int n, uint8_t ot, uint8_t ov);
