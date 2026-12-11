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
