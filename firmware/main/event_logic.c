// The calendar card's words (event_logic.h), compiled on the Mac too (tests/host/test_event_card.py).
#include "event_logic.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static struct tm local(int64_t at) { time_t t = (time_t)at; struct tm tm; localtime_r(&t, &tm); return tm; }
static void clock_words(int64_t at, bool half, char *out, size_t n)   // "4", "4:30", "4 PM"
{
    const struct tm tm = local(at);
    const int h = tm.tm_hour % 12 ? tm.tm_hour % 12 : 12;
    const char *s = !half ? "" : tm.tm_hour < 12 ? " AM" : " PM";
    if (tm.tm_min) snprintf(out, n, "%d:%02d%s", h, tm.tm_min, s);
    else snprintf(out, n, "%d%s", h, s);
}
static bool same_day(struct tm a, struct tm b) { return a.tm_yday == b.tm_yday && a.tm_year == b.tm_year; }

void event_when(int64_t start, int64_t end, int64_t now, char *out, size_t n)
{
    static const char DAY[7][4] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    char a[16], b[16];
    clock_words(end, true, b, sizeof(b));
    const struct tm s = local(start), e = local(end), t = local(now);
    if (start <= now) {   // (one that goes on past tomorrow says which day)
        const bool far = end - now >= 24 * 3600;
        snprintf(out, n, "Now, ends %s%s%s", far ? DAY[e.tm_wday % 7] : "", far ? " " : "", b);
        return;
    }
    clock_words(start, (s.tm_hour < 12) != (e.tm_hour < 12) || end - start >= 12 * 3600, a, sizeof(a));
    struct tm m = t;      // tomorrow's noon: right on the days the clocks change, too
    m.tm_mday++;
    m.tm_hour = 12;
    m.tm_isdst = -1;
    const bool tomorrow = same_day(local((int64_t)mktime(&m)), s);
    snprintf(out, n, "%s, %s to %s", same_day(s, t) ? "Today" : tomorrow ? "Tomorrow" : DAY[s.tm_wday % 7], a, b);
}

static void span(int min, char *out, size_t n)
{
    const unsigned h = (unsigned)min / 60 % 100, m = (unsigned)min % 60;
    if (!h) snprintf(out, n, "%u min", m);
    else if (m) snprintf(out, n, "%u h %u min", h, m);
    else snprintf(out, n, "%u h", h);
}
int event_chips(int64_t start, int64_t end, int64_t now, int drive_min, char out[2][32])
{
    char w[16];
    int k = 0;
    if (drive_min > 0 && drive_min < 24 * 60) {
        span(drive_min, w, sizeof(w));
        snprintf(out[k++], 32, "%s drive", w);
    } else drive_min = 0;
    if (start <= now) {
        if (end <= now) return k;
        span((int)((end - now + 59) / 60), w, sizeof(w));
        snprintf(out[k++], 32, "%s left", w);
    } else if (drive_min && start - drive_min * 60 >= now) {
        clock_words(start - drive_min * 60, false, w, sizeof(w));
        snprintf(out[k++], 32, "Leave by %s", w);
    }
    return k;
}

typedef struct { char *w, *end; bool ok; } put_t;
static void raw(put_t *p, const char *s)
{
    const size_t k = strlen(s);
    if (!p->ok || p->w + k > p->end) { p->ok = false; return; }
    memcpy(p->w, s, k);
    p->w += k;
}
static void str(put_t *p, const char *s)
{
    raw(p, "\"");
    for (; *s; s++) {
        const unsigned char c = (unsigned char)*s;
        const char one[3] = { c == '"' || c == '\\' ? '\\' : c < 32 ? ' ' : (char)c, c == '"' || c == '\\' ? (char)c : 0, 0 };
        raw(p, one);
    }
    raw(p, "\"");
}
static void field(put_t *p, const char *key, const char *s)
{
    if (!*s) return;
    raw(p, ",\"");
    raw(p, key);
    raw(p, "\":");
    str(p, s);
}
bool event_card_json(char *out, size_t n, const now_event_t *e, const event_more_t *m, int64_t now, bool map)
{
    static const event_more_t NONE;
    if (!out || n < 32 || e->end <= now) return false;
    if (!m) m = &NONE;
    put_t p = { out, out + n - 1, true };
    char w[64], c[2][32];
    event_when(e->start, e->end, now, w, sizeof(w));
    raw(&p, "{\"event\":1");
    field(&p, "when", w);
    field(&p, "title", m->title[0] ? m->title : e->title);
    field(&p, "where", m->place);
    field(&p, "street", m->street);
    const int k = event_chips(e->start, e->end, now, m->drive_min, c);
    for (int i = 0; i < k; i++) { raw(&p, i ? "," : ",\"chips\":["); str(&p, c[i]); }
    if (k) raw(&p, "]");
    field(&p, "notes", m->notes);
    if (map && place_id_ok(m->map)) { field(&p, "map", m->map); field(&p, "addr", m->addr); }
    raw(&p, "}");
    *p.w = 0;
    return p.ok;
}

bool event_is_json(const char *json) { return json && !strncmp(json, "{\"event\":1", 10); }   // only ever made here
bool event_parse(const char *json, event_card_t *c)
{
    memset(c, 0, sizeof(*c));
    if (!event_is_json(json)) return false;
    place_json_str(json, "when", c->when, sizeof(c->when));
    place_json_str(json, "title", c->title, sizeof(c->title));
    place_json_str(json, "where", c->place, sizeof(c->place));
    place_json_str(json, "street", c->street, sizeof(c->street));
    place_json_str(json, "notes", c->notes, sizeof(c->notes));
    place_json_str(json, "addr", c->addr, sizeof(c->addr));
    if (!place_json_str(json, "map", c->map, sizeof(c->map)) || !place_id_ok(c->map)) c->map[0] = 0;
    c->nchips = place_json_strs(json, "chips", c->chips[0], sizeof(c->chips[0]), 2);
    return c->when[0] && c->title[0];
}
