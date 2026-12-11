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
