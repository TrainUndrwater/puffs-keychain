// music_logic.c: see music_logic.h. No LVGL, no ESP-IDF: the host tests build it.
#include "music_logic.h"
#include <stdio.h>
#include <string.h>

#define PAGE_W 466
#define PAGES  4

int music_page_after(float rest, int start_page)
{
    int page = rest > 0 ? 0 : (int)((-rest + PAGE_W / 2) / PAGE_W);
    if (page > start_page + 1) page = start_page + 1;
    if (page < start_page - 1) page = start_page - 1;
    if (page < 0) page = 0;
    if (page > PAGES - 1) page = PAGES - 1;
    return page;
}

const char *music_repeat_next(const char *cur)
{
    if (!strcmp(cur, "all")) return "one";
    if (!strcmp(cur, "one")) return "off";
    return "all";
}

int music_slider_value(int x, int w)
{
    if (w <= 0) return 0;
    int v = (x * 100 + w / 2) / w;
    return v < 0 ? 0 : v > 100 ? 100 : v;
}

bool music_untick_allowed(bool ticked, int ticked_count)
{
    return !ticked || ticked_count > 1;
}

// "Album · Bedroom · 2 h ago": the room it last played in (owner, 11 Dec 10:18), each part if known
void music_rec_line(char *out, size_t n, const char *kind, const char *room, const char *ago)
{
    const char *k = !strcmp(kind, "album") ? "Album" : !strcmp(kind, "station") ? "Station" : "Playlist";
    int o = snprintf(out, n, "%s", k);
    if (room && *room && o >= 0 && (size_t)o < n) o += snprintf(out + o, n - o, " · %s", room);
    if (ago && *ago && o >= 0 && (size_t)o < n) snprintf(out + o, n - o, " · %s", ago);
}

// The picture cache's slot for one more picture of this kind (n = its size): a free slot, else
// the least recently used of the same kind once that kind has `keep`; -1 = none free.
int music_pc_slot(const int *kind, const int64_t *used, int cap, int n, int keep)
{
    int have = 0, oldest = -1, free_slot = -1;
    for (int i = 0; i < cap; i++) {
        if (!kind[i]) { if (free_slot < 0) free_slot = i; continue; }
        if (kind[i] != n) continue;
        have++;
        if (oldest < 0 || used[i] < used[oldest]) oldest = i;
    }
    if (have >= keep) return oldest;
    return free_slot;
}

// FNV-1a: the cache key for a picture's full id (a speaker's link can be long)
uint32_t music_pic_key(const char *s)
{
    uint32_t h = 2166136261u;
    for (; s && *s; s++) { h ^= (uint8_t)*s; h *= 16777619u; }
    return h ? h : 1;
}

// Home is Music's Now playing while Sonos plays in the chosen group, and for 5 minutes after it's
// paused; stopped (or paused longer) home is the pal again (owner, 11 Dec 11:26, mockup v5).
#define MUSIC_HOME_PAUSED_MS (5 * 60 * 1000)
bool music_home_is_music(const char *state, int64_t paused_ms)
{
    if (!state) return false;
    if (!strcmp(state, "playing") || !strcmp(state, "transitioning")) return true;
    return !strcmp(state, "paused") && paused_ms >= 0 && paused_ms < MUSIC_HOME_PAUSED_MS;
}

// Music closing: keep the playing track's art and backdrop (pair bytes) only if the largest
// free PSRAM block stays well above what Pals needs for its stills (~825 KB, 11 Dec 11:26 run).
#define MUSIC_KEEP_ABOVE (900 * 1024)
bool music_keep_on_close(size_t largest_free, size_t pair)
{
    return largest_free > pair && largest_free - pair > MUSIC_KEEP_ABOVE;
}

// Sonos playing anywhere counts (owner, 11 Dec 11:43): the chosen group is idle but another plays,
// so the keychain follows it. The first playing room that leads its group; -1 = no need.
int music_pick_playing(const bool *playing, const bool *leads, const bool *selected, int n)
{
    for (int i = 0; i < n; i++) if (selected[i] && playing[i]) return -1;   // the chosen group plays
    for (int i = 0; i < n; i++) if (playing[i] && leads[i]) return i;
    return -1;
}

// The backdrop once per track: the Mac's small blurred cover (sn px) smoothly enlarged to the
// screen (dn px), bilinear, with a 4x4 ordered dither so the dark gradient doesn't band in
// RGB565. Then a swipe only copies it (owner, 11 Dec 12:33: 3x blocks, and it vanished on swipes).
void music_upscale_backdrop(const uint16_t *src, int sn, uint16_t *dst, int dn)
{
    music_upscale_backdrop_rows(src, sn, dst, dn, 0, dn);
}

// How many strips the screen-sized backdrop goes in: PSRAM is in pieces (the 466 px one, 424 KB,
// never fit: largest piece 376 KB on the keychain, 11 Dec 12:51), so it's cut into rows, each its
// own allocation. The fewest strips (2..max) that each take at most half the largest piece, and
// only with margin left over in all; 0 = no room: the 3x-scaled fallback.
int music_backdrop_strips(size_t free_total, size_t largest, int dn, int max_strips, size_t margin)
{
    size_t total = (size_t)dn * dn * 2;
    if (free_total < total + margin) return 0;
    for (int n = 2; n <= max_strips; n++) {
        size_t rows = (size_t)(dn + n - 1) / n;
        if (rows * dn * 2 <= largest / 2) return n;   // two fit in the largest piece: the next one likely fits too
    }
    return 0;
}

// rows y0..y1-1 of the screen-sized picture into dst (dst's first row is y0). The dither and the
// sampling use the screen's own y, so strips made separately meet with no seam.
void music_upscale_backdrop_rows(const uint16_t *src, int sn, uint16_t *dst, int dn, int row0, int row1)
{
    static const uint8_t bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    for (int y = row0; y < row1; y++) {
        int fy = ((2 * y + 1) * sn * 256) / (2 * dn) - 128;   // source y, 8.8 fixed, pixel centres
        if (fy < 0) fy = 0;
        int y0 = fy >> 8, wy = fy & 255, y1 = y0 + 1 < sn ? y0 + 1 : y0;
        const uint16_t *r0 = src + y0 * sn, *r1 = src + y1 * sn;
        for (int x = 0; x < dn; x++) {
            int fx = ((2 * x + 1) * sn * 256) / (2 * dn) - 128;
            if (fx < 0) fx = 0;
            int x0 = fx >> 8, wx = fx & 255, x1 = x0 + 1 < sn ? x0 + 1 : x0;
            uint16_t p[4] = { r0[x0], r0[x1], r1[x0], r1[x1] };
            int w[4] = { (256 - wx) * (256 - wy), wx * (256 - wy), (256 - wx) * wy, wx * wy };
            int r = 0, g = 0, b = 0;
            for (int k = 0; k < 4; k++) {   // in 8-bit per channel
                r += (((p[k] >> 11) * 527 + 23) >> 6) * w[k];
                g += ((((p[k] >> 5) & 63) * 259 + 33) >> 6) * w[k];
                b += (((p[k] & 31) * 527 + 23) >> 6) * w[k];
            }
            int d = bayer[y & 3][x & 3];
            r = (r >> 16) + (d * 8 >> 4) - 4;   // +-half a 5-bit step
            g = (g >> 16) + (d * 4 >> 4) - 2;   // +-half a 6-bit step
            b = (b >> 16) + (d * 8 >> 4) - 4;
            r = r < 0 ? 0 : r > 255 ? 255 : r;
            g = g < 0 ? 0 : g > 255 ? 255 : g;
            b = b < 0 ? 0 : b > 255 ? 255 : b;
            dst[(y - row0) * dn + x] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        }
    }
}

// Speakers: the rooms in the music first, then the rest, each in its own order (owner, 11 Dec 12:37)
void music_order_selected(const bool *selected, int n, int *order)
{
    int k = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < n; i++) if (selected[i] == (pass == 0)) order[k++] = i;
}

// Recent: the one playing now goes first (owner, 11 Dec 12:37). Returns where it was, or -1.
int music_playing_index(const bool *playing, int n)
{
    for (int i = 0; i < n; i++) if (playing[i]) return i;
    return -1;
}
