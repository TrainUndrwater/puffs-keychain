#include "vnotes_logic.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

const char *vn_end_name(vn_end_t e)
{
    static const char *const N[] = { "stop", "limit", "card", "battery", "off", "restart" };
    return (unsigned)e < sizeof(N) / sizeof(N[0]) ? N[e] : "stop";
}

void vn_dur(char *out, size_t n, uint32_t s)
{
    unsigned h = s / 3600, m = s / 60 % 60, x = s % 60;
    if (h) snprintf(out, n, "%u:%02u:%02u", h, m, x);
    else snprintf(out, n, "%u:%02u", m, x);
}

static int day_no(const struct tm *t)   // days since a fixed day, by the calendar (a 23 h day still counts as one)
{
    int y = t->tm_year + 1900, m = t->tm_mon + 1;
    if (m < 3) { y--; m += 12; }
    return 365 * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + t->tm_mday;
}

void vn_when(char *out, size_t n, time_t at, time_t now)
{
    if (n) out[0] = 0;
    if (at <= 0) return;
    struct tm a, b;
    localtime_r(&at, &a);
    localtime_r(&now, &b);
    char clock[16], day[16];
    int h = a.tm_hour % 12;
    snprintf(clock, sizeof(clock), "%d:%02d %s", h ? h : 12, a.tm_min, a.tm_hour < 12 ? "AM" : "PM");
    int ago = day_no(&b) - day_no(&a);
    if (ago == 0) snprintf(day, sizeof(day), "Today");
    else if (ago == 1) snprintf(day, sizeof(day), "Yesterday");
    else if (ago > 1 && ago < 7) strftime(day, sizeof(day), "%a", &a);
    else {
        char mon[8];
        strftime(mon, sizeof(mon), "%b", &a);
        snprintf(day, sizeof(day), "%s %d", mon, a.tm_mday);
    }
    snprintf(out, n, "%s, %s", day, clock);
}

void vn_meta(char *out, size_t n, vn_state_t st, const char *when, int left)
{
    if (st == VN_WRITING) snprintf(out, n, "Writing it up");
    else if (st == VN_SAVED) snprintf(out, n, "Saved. Waiting for your Mac");
    else if (st == VN_DONE && left > 0) snprintf(out, n, "%s%s%d to-do%s", when, when[0] ? " \xC2\xB7 " : "", left, left == 1 ? "" : "s");
    else if (st == VN_EMPTY) snprintf(out, n, "%s%sNo words heard", when, when[0] ? " \xC2\xB7 " : "");
    else snprintf(out, n, "%s", when);
}

int vn_level(float db)
{
    float v = (db + 60.0f) * (100.0f / 48.0f);
    return v <= 0 ? 0 : v >= 100 ? 100 : (int)(v + 0.5f);
}

void vn_wave_reset(vn_wave_t *w) { memset(w, 0, sizeof(*w)); w->per = 5; }

void vn_wave_add(vn_wave_t *w, float db)
{
    int v = vn_level(db);
    if (v > w->peak) w->peak = (uint8_t)v;
    if (++w->got < w->per) return;
    w->cell[w->n++] = w->peak;
    w->peak = 0;
    w->got = 0;
    if (w->n < VN_BARS * 2) return;
    for (int i = 0; i < VN_BARS; i++) {
        uint8_t a = w->cell[2 * i], b = w->cell[2 * i + 1];
        w->cell[i] = a > b ? a : b;
    }
    w->n = VN_BARS;
    w->per *= 2;
}

void vn_wave_bars(const vn_wave_t *w, uint8_t bars[VN_BARS])
{
    for (int i = 0; i < VN_BARS; i++) {
        if (!w->n) { bars[i] = 0; continue; }
        int a = i * w->n / VN_BARS, b = (i + 1) * w->n / VN_BARS;
        uint8_t v = w->cell[a];
        for (int k = a + 1; k < b; k++) if (w->cell[k] > v) v = w->cell[k];
        bars[i] = v;
    }
}

bool vn_id_ok(const char *id)
{
    size_t n = id ? strlen(id) : 0;
    if (n < 6 || n >= VN_ID_MAX) return false;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)id[i]) && id[i] != '_' && id[i] != '-') return false;
    const char *k = strstr(id, "_note");
    return k && k > id && (!k[5] || !strcmp(k + 5, "_2"));
}

static bool has(const char *s, const char *w)   // a whole word or phrase, s already " like this "
{
    char b[48];
    snprintf(b, sizeof(b), " %s ", w);
    return strstr(s, b) != NULL;
}

bool vn_wants_note(const char *said)
{
    char s[132];
    size_t o = 0;
    s[o++] = ' ';
    for (const char *p = said ? said : ""; *p && o < sizeof(s) - 2; p++) {
        if (*p == '\'') continue;
        char c = isalnum((unsigned char)*p) ? (char)tolower((unsigned char)*p) : ' ';
        if (c == ' ' && s[o - 1] == ' ') continue;
        s[o++] = c;
    }
    if (s[o - 1] != ' ') s[o++] = ' ';
    s[o] = 0;
    static const char *const NOT[] = { "what", "whats", "which", "when", "did", "read", "last", "find", "show", "play", "list",
                                       "delete", "stop", "dont", "how", "from", "yesterday" };
    for (size_t i = 0; i < sizeof(NOT) / sizeof(NOT[0]); i++) if (has(s, NOT[i])) return false;
    static const char *const DO[] = { "start", "take", "record", "make", "begin", "new", "leave", "open", "do" };
    bool go = false;
    for (size_t i = 0; i < sizeof(DO) / sizeof(DO[0]); i++) go |= has(s, DO[i]);
    if (!go) return false;
    if (has(s, "voice note") || has(s, "voice notes") || has(s, "voice memo") || has(s, "voice recording")) return true;
    return (has(s, "record") || has(s, "recording")) &&
           (has(s, "meeting") || has(s, "conversation") || has(s, "start recording") || has(s, "record this") || has(s, "record a note"));
}

void vn_log_line(char *out, size_t n, const vn_rec_t *r)
{
    snprintf(out, n, "vnote id=%s from=%s end=%s rec_s=%lu.%lu pause_s=%lu.%lu lost_ms=%lu peak_db=%d saved=%s", r->id,
             r->chat ? "chat" : "app", vn_end_name(r->end), (unsigned long)(r->rec_ms / 1000), (unsigned long)(r->rec_ms % 1000 / 100),
             (unsigned long)(r->pause_ms / 1000), (unsigned long)(r->pause_ms % 1000 / 100), (unsigned long)r->lost_ms,
             (int)(r->peak_db < 0 ? r->peak_db - 0.5f : r->peak_db + 0.5f), r->saved ? "yes" : "no");
}
