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
void music_upscale_backdrop_rows(const uint16_t *src, int sn, uint16_t *dst, int dn, int y0, int y1);
int music_backdrop_strips(size_t free_total, size_t largest, int dn, int max_strips, size_t margin);
void music_upscale_backdrop(const uint16_t *src, int sn, uint16_t *dst, int dn);
void music_order_selected(const bool *selected, int n, int *order);
int music_playing_index(const bool *playing, int n);
int music_pick_playing(const bool *playing, const bool *leads, const bool *selected, int n);
bool music_home_is_music(const char *state, int64_t paused_ms);
bool music_keep_on_close(size_t largest_free, size_t pair);
int music_pc_slot(const int *kind, const int64_t *used, int cap, int n, int keep);
uint32_t music_pic_key(const char *s);
void music_rec_line(char *out, size_t n, const char *kind, const char *room, const char *ago);
