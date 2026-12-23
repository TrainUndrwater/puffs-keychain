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
enum { MG_WAIT, MG_VERTICAL, MG_VOLUME, MG_CLOSE, MG_PAGE, MG_IGNORE };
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
