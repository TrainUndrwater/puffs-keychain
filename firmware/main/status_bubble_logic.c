#include "status_bubble_logic.h"
#include <stdio.h>
#include <string.h>

const sb_size_t SB_ALONE = { 30, 15, 9, 14, 214 }, SB_SAID = { 54, 27, 14, 18, 214 };

int sb_mid(int a, int b, int v) { return a + (b - a) * v / 1000; }
int sb_grown(int h)
{
    int v = (h - SB_ALONE.h) * 1000 / (SB_SAID.h - SB_ALONE.h);
    return v < 0 ? 0 : v > 1000 ? 1000 : v;
}
bool sb_inside(int w, int h, int round, int x, int y)
{
    if (x < 0 || y < 0 || x >= w || y >= h) return false;
    const int dx = x < round ? round - x : x >= w - round ? x - (w - round - 1) : 0, dy = y < round ? round - y : y >= h - round ? y - (h - round - 1) : 0;
    return dx * dx + dy * dy <= round * round;
}
bool sb_takes(int w, int h, int round, int x, int y)
{
    return sb_inside(w, h, round, x, y) || (h < SB_SAID.h && sb_inside(w, SB_SAID.h, SB_SAID.round, x, y));
}
uint32_t sb_colour(ui_bar_t what)
{
    switch (what) {
    case UI_BAR_UPDATING: return 0x8C4BE0;
    case UI_BAR_DRAWING:  return 0xF0872B;
    case UI_BAR_MUSIC:    return 0x2FA653;
    case UI_BAR_LOW:      return 0xE5392F;
    case UI_BAR_NOTHING:  break;
    }
    return 0;
}
// s cut by whole letters till it, an ellipsis and what comes after fit
static void cut(const char *s, const char *after, int max, int (*text_w)(const char *), char *out, size_t n)
{
    char t[128];
    int k = (int)strlen(s);
    if (k > 100) k = 100;
    while (k > 0) {
        while (k > 0 && ((unsigned char)s[k] & 0xC0) == 0x80) k--;
        while (k > 0 && s[k - 1] == ' ') k--;
        snprintf(t, sizeof(t), "%.*s\xE2\x80\xA6%s", k, s, after);
        if (text_w(t) <= max) break;
        k--;
    }
    snprintf(out, n, "%s", t);
}
void sb_rooms(const char *first, const char *second, int count, int max, int (*text_w)(const char *), char *out, size_t n)
{
    char t[128], more[16] = "";
    if (!first || !*first) first = "Speakers";
    if (count == 2 && second && *second) {
        snprintf(t, sizeof(t), "%.60s, %.60s", first, second);
        if (text_w(t) <= max) { snprintf(out, n, "%s", t); return; }
    }
    if (count > 1) snprintf(more, sizeof(more), " + %d", count - 1);
    snprintf(t, sizeof(t), "%.100s%s", first, more);
    if (strlen(first) <= 100 && text_w(t) <= max) { snprintf(out, n, "%s", t); return; }
    cut(first, more, max, text_w, out, n);
}
void sb_say(const char *ways, int max, int (*text_w)(const char *), char *out, size_t n)
{
    char t[64] = "";
    for (;;) {
        const int k = (int)strcspn(ways, "\n");
        snprintf(t, sizeof(t), "%.*s", k, ways);
        if (text_w(t) <= max) { snprintf(out, n, "%s", t); return; }
        if (!ways[k]) break;
        ways += k + 1;
    }
    cut(t, "", max, text_w, out, n);
}
