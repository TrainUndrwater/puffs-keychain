#include "now_logic.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

bool now_fresh(int64_t at, int64_t now) { return at > 0 && now >= at - 120 && now - at < NOW_FRESH_S; }   // (the Mac's clock may be a little ahead)

now_top_t now_top(bool event, bool alert) { return event ? alert ? TOP_BOTH : TOP_EVENT : alert ? TOP_ALERT : TOP_NONE; }
now_bottom_t now_bottom(bool playing, bool recent) { return playing ? BOTTOM_PLAYING : recent ? BOTTOM_AGAIN : BOTTOM_NONE; }
int now_rows(now_top_t top, bool weather, now_bottom_t bottom, now_place_t out[NOW_CELLS])
{
    static const int FIRST[NOW_CELLS] = { 181, 188, 128, 62 }, W[NOW_CELLS][4] = { { 0 }, { 430, 430, 430 }, { 410, 430, 410 }, { 364, 430, 372 } };   // by how many rows; NOW_TOP, NOW_WEATHER, NOW_BOTTOM
    int n = 0;
    if (top != TOP_NONE) out[n++].what = NOW_TOP;
    if (weather) out[n++].what = NOW_WEATHER;
    if (bottom != BOTTOM_NONE) out[n++].what = NOW_BOTTOM;
    out[n].what = NOW_BRIGHT;
    for (int i = 0; i <= n; i++) {
        const int w = i < n ? W[n][out[i].what] : 350;
        out[i] = (now_place_t){ out[i].what, (466 - w) / 2, FIRST[n] + i * (NOW_CELL_H + NOW_GAP), w, NOW_CELL_H, NOW_CELL_R, n == NOW_ROWS };
    }
    return n + 1;
}
int now_scroll_full(int n) { return n <= 1 ? 0 : n == NOW_CELLS ? 127 : 74; }
int now_bright_y(int scroll, int own, int full)
{
    int late = full > 0 ? (NOW_HIDDEN_Y - own) * (full - scroll) / full : 0;   // what it still has to catch up
    return own - scroll + (scroll < 0 ? NOW_HIDDEN_Y - own : late > 0 ? late : 0);
}
int now_glass_x(int y0, int y1, int pad)
{
    int a = y0 < 233 ? 233 - y0 : y0 - 233, b = y1 < 233 ? 233 - y1 : y1 - 233, d = a > b ? a : b, r = 233 - pad;
    return d >= r ? 233 : (int)ceilf(233 - sqrtf((float)(r * r - d * d)));
}

static int day_of(int64_t at)   // days, by the local calendar
{
    time_t t = (time_t)at;
    struct tm tm;
    localtime_r(&t, &tm);
    tm.tm_hour = 12;
    tm.tm_min = tm.tm_sec = 0;
    tm.tm_isdst = -1;
    return (int)((mktime(&tm) + 43200) / 86400);   // (noon to noon: a clock change is an hour, never a day)
}
int now_event(const now_event_t *ev, int n, int64_t now)
{
    int on = -1, next = -1, tom = -1, today = day_of(now);
    for (int i = 0; i < n; i++) {
        const now_event_t *e = &ev[i];
        if (e->end - e->start <= NOW_LONG_S || e->end <= now) continue;
        if (e->start <= now) { if (on < 0 || e->end < ev[on].end) on = i; }        // two at once: the one that ends first
        else if (day_of(e->start) == today) { if (next < 0 || e->start < ev[next].start) next = i; }
        else if (day_of(e->start) == today + 1) { if (tom < 0 || e->start < ev[tom].start) tom = i; }
    }
    if (on >= 0) return on;
    if (next >= 0) return next;
    time_t t = (time_t)now;
    struct tm tm;
    localtime_r(&t, &tm);
    return tm.tm_hour >= NOW_EVENING ? tom : -1;
}
static void clock_of(int64_t at, bool words, bool half_too, char *out, size_t n)   // "4", "4:30"; in words "noon"; half_too: "4 PM"
{
    time_t t = (time_t)at;
    struct tm tm;
    localtime_r(&t, &tm);
    int h = tm.tm_hour % 12 ? tm.tm_hour % 12 : 12, m = tm.tm_min;
    if (words && !m && h == 12) { snprintf(out, n, tm.tm_hour ? "noon" : "midnight"); return; }
    const char *half = !half_too ? "" : tm.tm_hour < 12 ? " AM" : " PM";
    if (m) snprintf(out, n, "%d:%02d%s", h, m, half);
    else snprintf(out, n, "%d%s", h, half);
}
void now_event_words(const now_event_t *ev, int64_t now, now_event_words_t *out)
{
    char till[16];
    memset(out, 0, sizeof(*out));
    snprintf(out->title, sizeof(out->title), "%s", ev->title);
    out->ends = ev->start <= now;
    clock_of(out->ends ? ev->end : ev->start, false, false, out->big, sizeof(out->big));
    if (out->ends) {
        int min = (int)((ev->end - now + 59) / 60);
        if (min < 60) snprintf(out->sub, sizeof(out->sub), "%d min left", min);
        else if (min % 60) snprintf(out->sub, sizeof(out->sub), "%d h %d min left", min / 60, min % 60);
        else snprintf(out->sub, sizeof(out->sub), "%d h left", min / 60);
        return;
    }
    clock_of(ev->end, true, false, till, sizeof(till));
    if (day_of(ev->start) == day_of(now)) {
        snprintf(out->less, sizeof(out->less), "To %s", till);
        clock_of(ev->end, true, true, till, sizeof(till));
        snprintf(out->sub, sizeof(out->sub), "Until %s", till);
        return;
    }
    static const char DAY[7][4] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    time_t t = (time_t)ev->start;
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(out->sub, sizeof(out->sub), "Tomorrow to %s", till);
    snprintf(out->less, sizeof(out->less), "%s to %s", DAY[tm.tm_wday], strcmp(till, "midnight") ? till : "12 AM");   // (the shorter one)
}

bool now_again_tap(now_again_t *s, int64_t *since, int64_t now)
{
    if (*s == AGAIN_STARTING) return false;
    *s = AGAIN_STARTING;
    *since = now;
    return true;
}
bool now_again_step(now_again_t *s, int64_t since, int64_t now, int res)
{
    if (*s != AGAIN_STARTING || (!res && now - since < NOW_AGAIN_MS)) return false;
    *s = res > 0 ? AGAIN_IDLE : AGAIN_FAILED;
    return true;
}
now_again_t now_press_true(now_again_t s, now_press_t what, bool playing) { return playing == (what != PRESS_PAUSE) ? AGAIN_IDLE : s; }
bool now_shows_pause(now_again_t s, now_press_t what, bool playing) { return s == AGAIN_STARTING || s == AGAIN_RETRYING ? what != PRESS_PAUSE : playing; }
bool now_bars_on(now_again_t s, now_press_t what, bool playing) { return playing && now_shows_pause(s, what, playing); }
static void say(now_lines_t *o, const char *a, const char *b, size_t n) { if (n && o->n < 3) snprintf(o->t[o->n++], sizeof(o->t[0]), "%s%.*s", a, (int)n, b); }
void now_music_says(now_again_t s, now_press_t what, bool last, const char *where, const char *why, now_lines_t *out)
{
    memset(out, 0, sizeof(*out));
    if ((s == AGAIN_STARTING || s == AGAIN_RETRYING) && what != PRESS_PAUSE) { say(out, s == AGAIN_STARTING ? "Starting..." : "Retrying...", "", 1); return; }
    if (s == AGAIN_FAILED) {
        say(out, "", why, strlen(why));
        say(out, what == PRESS_PAUSE ? "It didn't pause" : "It didn't start", "", 1);
        return;
    }
    if (last) say(out, *where ? "Play again in " : "Play again", where, strlen(where) + 1);
    say(out, "", where, strlen(where));
    const char *more = NULL;             // "Kitchen + 2": the room alone
    for (const char *p = where; (p = strstr(p, " + ")); p++) more = p;
    if (more) say(out, "", where, (size_t)(more - where));
}
