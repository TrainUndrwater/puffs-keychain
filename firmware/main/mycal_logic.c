#include "mycal_logic.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static bool word(char c) { return isalnum((unsigned char)c) || c == '_'; }
static bool at_word(const char *from, const char *p) { return p == from || !word(p[-1]); }
static const char *sp(const char *p) { while (*p && isspace((unsigned char)*p)) p++; return p; }
static size_t starts(const char *p, const char *w) { const size_t n = strlen(w); return strncasecmp(p, w, n) ? 0 : n; }
static size_t starts_any(const char *p, const char *const *w) { for (; *w; w++) { const size_t n = starts(p, *w); if (n) return n; } return 0; }
static void trim(char *s, const char *off)   // both ends
{
    size_t k = strlen(s), a = strspn(s, off);
    while (k > a && strchr(off, s[k - 1])) k--;
    memmove(s, s + a, k - a);
    s[k - a] = 0;
}

bool mcl_wanted(int64_t start, int64_t end, bool allday, const char *title, int64_t from, int64_t to, int64_t now)
{
    return !allday && start && end - start > MCL_LONGER_S && start < to && end > from && end > now && title && *sp(title);
}
int mcl_keep(mcl_raw_t *list, int n, int most, const mcl_raw_t *one)
{
    for (int i = 0; i < n; i++)
        if (list[i].start == one->start && list[i].end == one->end && !strcmp(list[i].title, one->title)) {
            if (!list[i].where[0]) memcpy(list[i].where, one->where, sizeof(one->where));
            if (!list[i].notes[0]) memcpy(list[i].notes, one->notes, sizeof(one->notes));
            return n;
        }
    int i = n;
    while (i > 0 && (list[i - 1].start > one->start || (list[i - 1].start == one->start && list[i - 1].end > one->end))) i--;
    if (i >= most) return n;
    if (n == most) n--;
    memmove(&list[i + 1], &list[i], (size_t)(n - i) * sizeof(*one));
    list[i] = *one;
    return n + 1;
}

// ---- words
static int utf8(const char *s, unsigned *cp)   // one letter: how many bytes it took
{
    const unsigned char *u = (const unsigned char *)s;
    const int n = u[0] < 0x80 ? 1 : u[0] >= 0xF0 ? 4 : u[0] >= 0xE0 ? 3 : u[0] >= 0xC0 ? 2 : 1;
    unsigned c = n == 1 ? u[0] : u[0] & (0x7F >> n);
    for (int i = 1; i < n; i++) { if ((u[i] & 0xC0) != 0x80) { *cp = 0xFFFD; return i; } c = c << 6 | (u[i] & 0x3F); }
    *cp = c;
    return n;
}
static const char *letter(unsigned c, char one[2])   // as the fonts can show it; "": it can't
{
    static const char LATIN[] = "AAAAAA?CEEEEIIIIDNOOOOO?OUUUUYT?aaaaaa?ceeeeiiiidnooooo?ouuuuyty";   // U+00C0 on
    one[1] = 0;
    if (c >= 32 && c < 127) { one[0] = (char)c; return one; }
    if (c == 0x2018 || c == 0x2019) return "'";
    if (c == 0x201C || c == 0x201D) return "\"";
    if (c == 0x2013 || c == 0x2014 || c == 0xB7) return "-";
    if (c == 0x2026) return "...";
    if (c == 0xA0 || c == 0x202F || (c < 32 && c)) return " ";
    if (c == 0xC6) return "AE";
    if (c == 0xE6) return "ae";
    if (c == 0xDF) return "ss";
    if (c >= 0xC0 && c <= 0xFF && LATIN[c - 0xC0] != '?') { one[0] = LATIN[c - 0xC0]; return one; }
    return "";
}
void mcl_plain(char *out, size_t n, const char *s)
{
    size_t k = 0;
    bool gap = false;
    while (*s && n) {
        unsigned c;
        char one[2];
        s += utf8(s, &c);
        for (const char *p = letter(c, one); *p; p++) {
            if (*p == ' ') { gap = k > 0; continue; }
            if (k + gap + 1 >= n) goto full;
            if (gap) out[k++] = ' ';
            gap = false;
            out[k++] = *p;
        }
    }
full:
    if (n) out[k] = 0;
}

// a link in the word that starts at p (from: the line's start): where it begins, else NULL. *end: past it
static const char *link_in(const char *p, const char *e)
{
    static const char *const TLD[] = { "com/", "us/", "net/", "org/", "io/", "app/", "me/", NULL };
    for (const char *q = p; q < e; q++) {
        if (!(q == p || !word(q[-1]))) continue;
        size_t k = starts(q, "www.");
        if (!k) k = starts(q, "mailto:");
        if (!k) k = starts(q, "tel:");
        if (!k && isalpha((unsigned char)*q)) {
            const char *r = q + 1;
            while (r < e && (isalnum((unsigned char)*r) || strchr("+.-", *r)) && r - q < 13) r++;
            if (r - q >= 2 && !strncmp(r, "://", 3)) k = (size_t)(r - q) + 3;
        }
        if (k && q + k < e) return q;
    }
    for (const char *q = p; q < e; q++) {          // name.com/something
        if (*q != '.' || q == p) continue;
        const size_t k = starts_any(q + 1, TLD);
        if (!k || q + 1 + k >= e) continue;
        const char *b = q;
        while (b > p && (word(b[-1]) || b[-1] == '-' || b[-1] == '.')) b--;
        while (b < q && !word(*b)) b++;
        if (b < q) return b;
    }
    return NULL;
}
static bool links_out(char *s)   // each to a space. true: there was one
{
    bool any = false;
    for (char *p = s; *p;) {
        if (isspace((unsigned char)*p)) { p++; continue; }
        char *e = p;
        while (*e && !isspace((unsigned char)*e)) e++;
        const char *l = link_in(p, e);
        if (l) { any = true; memset(s + (l - s), ' ', (size_t)(e - l)); }
        p = e;
    }
    return any;
}
static bool is_join(const char *s)
{
    static const char *const W[] = { "join the ", "join by ", "join with ", "join on ", "join zoom", "join teams", "join google", "join microsoft", "join webex",
        "join meeting", "join from", "join via", "joining info", "meeting id", "passcode", "pass code", "conference id", "dial-in", "dial in", "dial by",
        "one tap mobile", "find your local number", "video call", "google meet", "microsoft teams", "zoom meeting", "webex", "phone conference",
        "more phone numbers", "need help?", "meeting options", "sip:", "pin:", "do not edit this section", "is inviting you to", "scheduled zoom",
        "learn more about meet", NULL };
    for (const char *p = s; *p; p++) if (at_word(s, p) && starts_any(p, W)) return true;
    return false;
}
static bool is_rule(const char *s)   // -----, ====, a drawn line
{
    int n = 0;
    while (*s) {
        unsigned c;
        s += utf8(s, &c);
        if (!((c < 128 && (strchr("-_=~*:.", (int)c) || isspace((int)c))) || (c >= 0x2500 && c <= 0x257F))) return false;
        n++;
    }
    return n >= 8;
}
static bool is_phone(const char *s)
{
    const size_t k = strspn(s, " \t+()0123456789,#*.-");
    if (k < 7) return false;
    if (!s[k]) return true;
    return (!strncasecmp(s + k, "us", 2) || !strncasecmp(s + k, "uk", 2) || !strncasecmp(s + k, "ca", 2)) && !word(s[k + 2]);
}
static char *tag_end(char *p)   // at '<': its '>' when this is a tag, else NULL
{
    const char *q = sp(p + 1);
    if (*q == '/') q = sp(q + 1);
    return isalpha((unsigned char)*q) || *q == '!' ? strchr(q, '>') : NULL;
}
static bool tag_named(const char *p, const char *name, bool close)
{
    p = sp(p + 1);
    if (*p == '/') p++;
    else if (close) return false;
    const size_t k = starts(p, name);
    return k && !word(p[k]);
}
static void tags_out(char *s)
{
    static const char *const LINE[] = { "br", "p", "div", "li", "tr", "h1", "h2", "h3", "h4", "h5", "h6", NULL };
    char *w = s;
    bool any = false;
    for (char *p = s; *p && !any; p++) any = *p == '<' && tag_end(p);
    if (!any) return;
    for (char *p = s; *p;) {
        char *e = *p == '<' ? tag_end(p) : NULL;
        if (!e) { *w++ = *p++; continue; }
        const char *hide = tag_named(p, "style", false) ? "style" : tag_named(p, "script", false) ? "script" : NULL;
        if (hide && *sp(p + 1) != '/') {           // what's in it goes too
            char *q = e + 1;
            while (*q && !(*q == '<' && tag_named(q, hide, true))) q++;
            char *z = *q ? strchr(q, '>') : NULL;
            if (z) { *w++ = ' '; p = z + 1; continue; }
        }
        char c = ' ';
        for (const char *const *l = LINE; *l; l++) if (tag_named(p, *l, strcmp(*l, "br") != 0)) c = '\n';
        *w++ = c;
        p = e + 1;
    }
    *w = 0;
}
static void codes_out(char *s)   // &amp; and the like
{
    static const struct { const char *e, *c; } E[] = { { "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&apos;", "'" }, { "&nbsp;", " " },
        { "&rsquo;", "'" }, { "&lsquo;", "'" }, { "&ldquo;", "\"" }, { "&rdquo;", "\"" }, { "&ndash;", "-" }, { "&mdash;", "-" }, { "&hellip;", "..." } };
    char *w = s;
    for (char *p = s; *p;) {
        if (*p != '&') { *w++ = *p++; continue; }
        size_t i = 0, k = sizeof(E) / sizeof(E[0]);
        while (i < k && strncmp(p, E[i].e, strlen(E[i].e))) i++;
        if (i < k) { p += strlen(E[i].e); for (const char *c = E[i].c; *c; c++) *w++ = *c; continue; }
        char *end = p + 1;
        const bool hex = p[1] == '#' && (p[2] == 'x' || p[2] == 'X');
        const long v = p[1] == '#' && isxdigit((unsigned char)p[hex ? 3 : 2]) ? strtol(p + (hex ? 3 : 2), &end, hex ? 16 : 10) : 0;
        if (v > 0 && *end == ';') {                // (its UTF-8 is never longer than the code: "&#8217;")
            char one[2];
            const char *l = v < 0x10000 ? letter((unsigned)v, one) : "";
            if (v == 10) l = "\n";
            while (*l) *w++ = *l++;
            p = end + 1;
        } else *w++ = *p++;
    }
    *w = 0;
}
static void empty_brackets(char *s)   // "( )" once its link has gone
{
    for (char *p = s; *p; p++) {
        if (!strchr("<([", *p)) continue;
        char *q = (char *)sp(p + 1);
        if (*q && strchr(">)]", *q)) memset(p, ' ', (size_t)(q + 1 - p));
    }
}
void mcl_notes(char *out, size_t n, char *raw)
{
    char bare[400];
    size_t k = 0;
    bool joined = false, cut = false;
    if (n > MCL_NOTES + 1) n = MCL_NOTES + 1;
    out[0] = 0;
    tags_out(raw);
    codes_out(raw);
    for (char *l = raw, *next; l; l = next) {
        next = strpbrk(l, "\r\n");
        if (next) *next++ = 0;
        trim(l, " \t\f\v");
        if (is_join(l)) { joined = true; continue; }          // what follows a join line without a gap is its block (numbers, codes)
        if (!*l || is_rule(l)) { joined = false; continue; }
        if (joined || is_phone(l)) continue;
        const bool link = links_out(l);
        empty_brackets(l);
        mcl_plain(bare, sizeof(bare), l);
        trim(bare, " -:|*");
        if (!*bare || (link && strlen(bare) < 12)) continue;  // "Link:" with its link gone says nothing
        const char *mid = !k ? "" : strchr(".!?,;:", out[k - 1]) ? " " : ". ";
        const size_t need = strlen(mid) + strlen(bare);
        const size_t room = n - 1 - k;
        snprintf(out + k, n - k, "%s%s", mid, bare);
        if (need > room) { cut = true; break; }
        k += need;
    }
    if (!cut) return;
    k = n - 1 > 3 ? n - 1 - 3 : 0;                            // ended at a word
    out[k] = 0;
    char *gap = strrchr(out, ' ');
    if (gap) *gap = 0;
    for (k = strlen(out); k && strchr(" ,;:-.", out[k - 1]); k--) {}
    snprintf(out + k, n - k, "...");
}

static bool is_country(const char *s)
{
    static const char *const W[] = { "united states", "united states of america", "us", "usa", "u.s", "u.s.", "u.s.a", "u.s.a.", NULL };
    for (const char *const *w = W; *w; w++) if (!strcasecmp(s, *w)) return true;
    return false;
}
static bool is_zip(const char *s)
{
    for (int i = 0; i < 5; i++) if (!isdigit((unsigned char)s[i])) return false;
    if (!s[5]) return true;
    if (s[5] != '-') return false;
    for (int i = 6; i < 10; i++) if (!isdigit((unsigned char)s[i])) return false;
    return !s[10];
}
static bool is_state(const char *s)   // "IL", "IL 62101", "98101"
{
    if (is_zip(s)) return true;
    if (!isupper((unsigned char)s[0]) || !isupper((unsigned char)s[1])) return false;
    return !s[2] || (isspace((unsigned char)s[2]) && is_zip(sp(s + 2)));
}
static bool nowhere(const char *s)   // "TBD", "Zoom", "Microsoft Teams Meeting"
{
    static const char *const W[] = { "tba", "tbd", "tbc", "to be announced", "to be determined", "to be confirmed", "to be decided", "n/a", "na", "none", "online",
        "virtual", "remote", "zoom", "google meet", "meet", "microsoft teams", "teams", "video call", "videocall", "phone call", "phonecall", "phone", "call",
        "facetime", "skype", "webex", NULL };
    for (const char *const *w = W; *w; w++) {
        const size_t k = starts(s, *w);
        if (!k || word(s[k])) continue;
        const char *p = s + k;
        while (*p && (isspace((unsigned char)*p) || strchr(".:!-", *p))) p++;
        p += starts(p, "meeting") ? 7 : starts(p, "call") ? 4 : 0;
        while (*p && (isspace((unsigned char)*p) || *p == '.')) p++;
        if (!*p) return true;
    }
    return false;
}
static bool inside(const char *s)   // "Room 4", "Field #2": a place in a place
{
    static const char *const W[] = { "room", "rm", "suite", "floor", "conference", "conf", "desk", "bldg", "building", "gate", "field", "court", "lane", "table",
        "booth", "hall", NULL };
    for (const char *p = s; *p; p++) {
        if (!at_word(s, p)) continue;
        const size_t k = starts_any(p, W);
        if (!k || word(p[k])) continue;
        const char *q = p + k;
        if (*q == '.') q++;
        q = sp(q);
        if (*q == '#' || isalpha((unsigned char)*q)) q++;
        while (isdigit((unsigned char)*q)) q++;
        if (isalpha((unsigned char)*q)) q++;
        if (!*q) return true;
    }
    return false;
}
static bool is_street(const char *s)   // "4100 First Ave S", "12B Oak"
{
    const char *p = s;
    while (isdigit((unsigned char)*p)) p++;
    if (p == s) return false;
    if (*p == '-' && isdigit((unsigned char)p[1])) { p++; while (isdigit((unsigned char)*p)) p++; }
    if (isupper((unsigned char)*p)) p++;
    return isspace((unsigned char)*p) && word(*sp(p));
}
static bool is_unit(const char *s)
{
    static const char *const W[] = { "suite", "ste", "unit", "apt", "floor", "fl", NULL };
    if (*s == '#') return word(s[1]);
    const size_t k = starts_any(s, W);
    return k && !word(s[k]);
}
#define PARTS 12
static bool where(const char *raw, char *place, size_t pn, char *street, size_t sn, char *city, size_t cn, char *rest, size_t rn)
{   // rest: a street's state, zip and country, as they stand there
    char buf[300], part[PARTS][80];
    int n = 0, lines = 0;
    size_t all = 0;
    bool link;
    bool usa = false;
    place[0] = street[0] = city[0] = rest[0] = 0;
    snprintf(buf, sizeof(buf), "%s", raw);
    link = links_out(buf);
    for (char *l = buf, *next; l; l = next) {
        char w[170];
        next = strpbrk(l, "\r\n");
        if (next) *next++ = 0;
        mcl_plain(w, 161, l);
        trim(w, " ,-");
        if (is_country(w)) usa = true;
        if (!*w || is_country(w)) continue;
        if (!lines++ && nowhere(w)) return false;
        all += strlen(w) + 1;
        for (char *p = w, *c; p && n < PARTS; p = c) {
            c = strchr(p, ',');
            if (c) *c++ = 0;
            trim(p, " ");
            if (is_country(p)) usa = true;
            else if (*p) snprintf(part[n++], sizeof(part[0]), "%s", p);
        }
    }
    if (!n || (link && all < 13)) return false;
    int at = 0;
    while (at < n && !is_street(part[at])) at++;
    if (at == n) {
        snprintf(place, pn, "%s", part[0]);
        for (int i = 1; i < n && !city[0]; i++) if (!is_state(part[i])) snprintf(city, cn, "%s", part[i]);
        return n > 1 || !inside(part[0]);
    }
    if (at) snprintf(place, pn, "%s", part[0]);
    snprintf(street, sn, "%s", part[at]);
    for (int i = at + 1; i < n && !city[0]; i++) if (!is_state(part[i]) && !is_unit(part[i])) snprintf(city, cn, "%s", part[i]);
    for (char *p = city + strlen(city); p > city; p--)        // "Sampton IL 62101": the state off
        if (isspace((unsigned char)p[-1]) && is_state(p) && !is_zip(p)) { snprintf(rest, rn, "%s", p); p[-1] = 0; trim(city, " "); break; }
    for (int i = at + 1; i < n; i++) if (is_state(part[i])) {
        const size_t k = strlen(rest);
        snprintf(rest + k, rn - k, "%s%s", k ? " " : "", part[i]);
    }
    if (usa) {
        const size_t k = strlen(rest);
        snprintf(rest + k, rn - k, "%sUnited States", k ? ", " : "");
    }
    return true;
}
bool mcl_where(const char *raw, char *place, size_t pn, char *street, size_t sn, char *city, size_t cn)
{
    char rest[48];
    return where(raw, place, pn, street, sn, city, cn, rest, sizeof(rest));
}
void mcl_event(mcl_event_t *out, mcl_raw_t *raw, const char *home_city)
{
    char name[80], street[80], city[80], rest[48], line[170] = "";
    memset(out, 0, sizeof(*out));
    out->start = raw->start;
    out->end = raw->end;
    mcl_plain(out->title, 61, raw->title);
    if (!out->title[0]) snprintf(out->title, sizeof(out->title), "Event");
    const bool map = where(raw->where, name, sizeof(name), street, sizeof(street), city, sizeof(city), rest, sizeof(rest));
    snprintf(out->place, 61, "%.60s", name[0] ? name : street);
    if (name[0]) snprintf(line, sizeof(line), "%s", street);
    if (city[0] && strcasecmp(city, home_city ? home_city : "")) {
        const size_t k = strlen(line);
        snprintf(line + k, sizeof(line) - k, "%s%s", k ? ", " : "", city);
    }
    snprintf(out->street, 61, "%.60s", line);
    // a street with its city, or a name with its city, or a name of three words and more: anything less is in many towns
    int words = 0;
    for (const char *p = name; *p; p++) words += word(*p) && at_word(name, p);
    if (map && (street[0] || (city[0] && words >= 2) || words >= 3))
        snprintf(out->ask, sizeof(out->ask), "%.79s%s%.76s%s%s", street[0] ? street : name, city[0] ? ", " : "", city, street[0] && city[0] && rest[0] ? ", " : "", street[0] && city[0] ? rest : "");
    mcl_notes(out->notes, sizeof(out->notes), raw->notes);
}

bool mcl_due(int64_t now, int64_t at, int64_t tried, bool day)
{
    if (tried > now || at > now) return true;                  // (the clock was set back)
    if (tried > at) return now - tried >= MCL_RETRY_S;         // the last one failed
    return day || now - at >= MCL_EVERY_S;
}
