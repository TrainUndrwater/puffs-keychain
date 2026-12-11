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

void music_rec_line(char *out, size_t n, const char *kind, const char *ago)
{
    const char *k = !strcmp(kind, "album") ? "Album" : !strcmp(kind, "station") ? "Station" : "Playlist";
    if (ago && *ago) snprintf(out, n, "%s · %s", k, ago);
    else snprintf(out, n, "%s", k);
}
