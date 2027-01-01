#include "maps_logic.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "place_logic.h"

#define API "https://api.mapbox.com"

bool maps_kit_read(maps_kit_t *k, const char *json)
{
    memset(k, 0, sizeof(*k));
    if (!json || !place_json_str(json, "token", k->token, sizeof(k->token)) || !place_json_str(json, "v", k->v, sizeof(k->v))) return false;
    place_json_str(json, "home", k->home, sizeof(k->home));
    for (const char *p = k->token; *p; p++)
        if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || strchr("._-", *p))) return false;
    return !strncmp(k->token, "pk.", 3) && strlen(k->token) > 30 && k->v[0] && !strchr(k->v, '&');
}
bool maps_has_city(const char *ask) { return strchr(ask, ',') != NULL; }

// ---- a name's words: small letters, no accents, no apostrophes, "ctr" and "centre" as "center"
#define WORDS 12
typedef struct { char w[WORDS][24]; int n; } words_t;
static void words(words_t *o, const char *s, bool city)       // up to its first comma, unless city
{
    static const char FOLD[] = "aaaaaaaceeeeiiiidnooooo.ouuuuypyaaaaaaaceeeeiiiidnooooo.ouuuuypy";   // U+00C0...
    memset(o, 0, sizeof(*o));
    int k = 0;
    for (;; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == 0xC3 && (unsigned char)s[1] >= 0x80 && (unsigned char)s[1] < 0xC0) c = (unsigned char)FOLD[(unsigned char)*++s - 0x80];
        else if (c == 0xE2 && (unsigned char)s[1] == 0x80 && ((unsigned char)s[2] == 0x99 || (unsigned char)s[2] == 0x98)) { s += 2; continue; }
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        if (c == '\'') continue;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80) {
            if (o->n < WORDS && k < 23) o->w[o->n][k++] = (char)c;
            continue;
        }
        if (k) {
            char *w = o->w[o->n];
            if (!strcmp(w, "ctr") || !strcmp(w, "centre")) strcpy(w, "center");
            if (strcmp(w, "the") && strcmp(w, "and") && strcmp(w, "of") && strcmp(w, "at")) o->n++;
            else memset(w, 0, sizeof(o->w[0]));
            k = 0;
        }
        if (!c || (c == ',' && !city)) return;
    }
}
static bool in(const char *w, const char *const *list) { for (; *list; list++) if (!strcmp(w, *list)) return true; return false; }
static bool has(const words_t *a, const char *w) { for (int i = 0; i < a->n; i++) if (!strcmp(a->w[i], w)) return true; return false; }
maps_ask_t maps_ask(const char *ask)
{
    static const char *const NOT[] = { "zoom", "teams", "meet", "webex", "skype", "facetime", "online", "virtual", "remote", "video", "phone", "call", "tbd", "tba", "tbc",
        "http", "https", "www", "room", "rm", "suite", "floor", "desk", "house", "home", "apartment", "apt", NULL };
    static const char *const KIND[] = { "community", "center", "park", "school", "elementary", "middle", "high", "library", "church", "pool", "field", "fields", "gym", "hall", "city",
        "restaurant", "cafe", "coffee", "shop", "store", "mall", "beach", "theater", "theatre", "museum", "hospital", "clinic", "office", "hotel", "building", "court", "north", "south",
        "east", "west", "main", "public", "swim", "club", "studio", NULL };
    if (!ask || !*ask) return MAPS_NONE;
    if (ask[0] >= '1' && ask[0] <= '9' && strchr(ask, ' ')) return MAPS_STREET;
    if (strchr(ask, '@') || strstr(ask, "://")) return MAPS_NONE;
    words_t w;
    words(&w, ask, false);
    bool own = false;                                         // a word of its own: "Community Center" is any of them
    for (int i = 0; i < w.n; i++) {
        if (in(w.w[i], NOT)) return MAPS_NONE;
        own |= !in(w.w[i], KIND) && !(w.w[i][0] >= '0' && w.w[i][0] <= '9');
    }
    return own && w.n >= 2 && w.n < WORDS ? MAPS_NAME : MAPS_NONE;
}
bool maps_name_same(const char *asked, const char *got)
{
    static const char *const MORE[] = { "center", "school", "building", "restaurant", "cafe", "inc", "llc", NULL };
    words_t a, g;
    words(&a, asked, false);
    words(&g, got, true);
    if (!a.n || !g.n) return false;
    for (int i = 0; i < a.n; i++) if (!has(&g, a.w[i])) return false;
    for (int i = 0; i < g.n; i++) if (!has(&a, g.w[i]) && !in(g.w[i], MORE)) return false;
    return true;
}

typedef struct { char *w, *end; bool ok; } put_t;
static void raw(put_t *p, const char *s)
{
    const size_t k = strlen(s);
    if (!p->ok || p->w + k >= p->end) { p->ok = false; return; }
    memcpy(p->w, s, k + 1);
    p->w += k;
}
static void percent(put_t *p, const char *s)
{
    for (; *s; s++) {
        const unsigned char c = (unsigned char)*s;
        char b[4];
        const bool plain = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '.' || c == '_';
        if (plain) { b[0] = (char)c; b[1] = 0; }
        else snprintf(b, sizeof(b), "%%%02X", c);
        raw(p, b);
    }
}
static void point(put_t *p, const maps_at_t *at)
{
    char b[40];
    snprintf(b, sizeof(b), "%.5f,%.5f", at->lon, at->lat);
    raw(p, b);
}
bool maps_url_find(char *out, size_t n, const char *ask, const maps_at_t *near, const char *token)
{
    put_t p = { out, out + n, true };
    raw(&p, API "/search/geocode/v6/forward?q=");
    percent(&p, ask);
    raw(&p, "&limit=1&types=address&autocomplete=false");
    if (near && near->ok) { raw(&p, "&proximity="); point(&p, near); }
    raw(&p, "&access_token=");
    raw(&p, token);
    return p.ok;
}
bool maps_url_name(char *out, size_t n, const char *ask, const maps_at_t *near, const char *token)
{
    put_t p = { out, out + n, true };
    if (!near->ok) return false;
    raw(&p, API "/search/searchbox/v1/forward?q=");
    percent(&p, ask);
    raw(&p, "&limit=5&types=poi&exclude_fields=photos,reviews&proximity=");
    point(&p, near);
    raw(&p, "&access_token=");
    raw(&p, token);
    return p.ok;
}
// what follows "key": from at on; NULL: not there. (The answers are read without cJSON: its nodes would sit in fast memory)
static const char *after(const char *at, const char *key)
{
    char k[40];
    const int n = snprintf(k, sizeof(k), "\"%s\"", key);
    while ((at = strstr(at, k))) {
        at += n;
        while (*at == ' ' || *at == '\n' || *at == '\r' || *at == '\t') at++;
        if (*at != ':') continue;
        at++;
        while (*at == ' ' || *at == '\n' || *at == '\r' || *at == '\t') at++;
        return at;
    }
    return NULL;
}
static bool number(const char **p, double *v)
{
    char *end;
    while (**p == ' ' || **p == '\n' || **p == '\r' || **p == '\t') (*p)++;
    *v = strtod(*p, &end);
    if (end == *p) return false;
    *p = end;
    while (**p == ' ' || **p == '\n' || **p == '\r' || **p == '\t') (*p)++;
    return true;
}
static bool find_read(const char *json, maps_at_t *at, bool fair)
{
    *at = (maps_at_t){ 0 };
    const char *f = json ? after(json, "features") : NULL, *g = f && *f == '[' ? after(f, "geometry") : NULL, *c = g ? after(g, "coordinates") : NULL;
    const char *t = f ? after(f, "feature_type") : NULL, *m = f ? after(f, "match_code") : NULL, *s = m ? after(m, "confidence") : NULL;
    if (!c || *c != '[' || !t || strncmp(t, "\"address\"", 9) || !s) return false;
    if (fair) {
        const char *no = after(m, "address_number"), *st = after(m, "street");
        if (strncmp(s, "\"medium\"", 8) || !no || strncmp(no, "\"matched\"", 9) || !st || strncmp(st, "\"matched\"", 9)) return false;
    } else if (strncmp(s, "\"exact\"", 7) && strncmp(s, "\"high\"", 6)) return false;
    c++;
    if (!number(&c, &at->lon) || *c++ != ',' || !number(&c, &at->lat)) return false;
    return at->ok = fabs(at->lat) <= 85 && fabs(at->lon) <= 180 && (at->lat != 0 || at->lon != 0);
}
bool maps_find_read(const char *json, maps_at_t *at) { return find_read(json, at, false); }
bool maps_find_fair(const char *json, maps_at_t *at) { return find_read(json, at, true); }
void maps_find_why(const char *json, char *out, size_t n)
{
    const char *f = json ? after(json, "features") : NULL, *t = f ? after(f, "feature_type") : NULL, *m = f ? after(f, "match_code") : NULL, *s = m ? after(m, "confidence") : NULL;
    if (!t || *t != '"') { snprintf(out, n, "nothing"); return; }
    if (s && *s != '"') s = NULL;
    snprintf(out, n, "%.*s, %.*s", (int)strspn(t + 1, "abcdefghijklmnopqrstuvwxyz_"), t + 1, s ? (int)strspn(s + 1, "abcdefghijklmnopqrstuvwxyz") : 1, s ? s + 1 : "-");
    static const char *const PART[] = { "address_number", "street", "postcode", "place", "locality", "region", "country" };
    const char *end = m ? strchr(m, '}') : NULL;               // which parts it could not match: their kinds only
    for (int i = 0; end && i < (int)(sizeof(PART) / sizeof(PART[0])); i++) {
        const char *v = after(m, PART[i]);
        const size_t k = strlen(out);
        if (v && v < end && (!strncmp(v, "\"unmatched\"", 11) || !strncmp(v, "\"not_applicable\"", 16) || !strncmp(v, "\"inferred\"", 10) || !strncmp(v, "\"plausible\"", 11)))
            snprintf(out + k, n - k, "; %s %.*s", PART[i], (int)strspn(v + 1, "abcdefghijklmnopqrstuvwxyz_"), v + 1);
    }
}
// ---- the search by name. Its answer's order of things isn't promised, so this one is read by its brackets
static const char *skip(const char *p)                        // past one value; NULL: cut short
{
    int deep = 0;
    bool str = false;
    for (; *p; p++) {
        if (str) { if (*p == '\\' && p[1]) p++; else if (*p == '"') { str = false; if (!deep) return p + 1; } }
        else if (*p == '"') str = true;
        else if (*p == '{' || *p == '[') deep++;
        else if (*p == '}' || *p == ']') { if (!deep) return p; if (!--deep) return p + 1; }
        else if (*p == ',' && !deep) return p;
    }
    return NULL;
}
static const char *ws(const char *p) { while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++; return p; }
static const char *member(const char *o, const char *key)     // of this object, not of one inside it
{
    if (!o || *o != '{') return NULL;
    const size_t k = strlen(key);
    for (o = ws(o + 1); *o == '"';) {
        const char *name = o + 1, *e = skip(o);
        if (!e) return NULL;
        const bool it = (size_t)(e - 1 - name) == k && !memcmp(name, key, k);
        o = ws(e);
        if (*o != ':') return NULL;
        o = ws(o + 1);
        if (it) return o;
        if (!(o = skip(o))) return NULL;
        o = ws(o);
        if (*o != ',') return NULL;
        o = ws(o + 1);
    }
    return NULL;
}
static bool text(const char *v, char *out, size_t n)          // a string's own letters; false: none, or longer than out
{
    size_t k = 0;
    if (!v || *v != '"') return false;
    for (v++; *v && *v != '"'; v++) {
        if (k + 3 > n) return false;
        if (*v != '\\') { out[k++] = *v; continue; }
        if (*++v == 'u') {
            unsigned c = 0;
            for (int i = 1; i <= 4; i++) { const char h = v[i]; if (!h) return false; c = c * 16 + (unsigned)(h <= '9' ? h - '0' : (h | 32) - 'a' + 10); }
            v += 4;
            if (c == 0x2019) c = '\'';
            if (c >= 0x80 && c < 0x800) { out[k++] = (char)(0xC0 | c >> 6); out[k++] = (char)(0x80 | (c & 63)); }
            else out[k++] = c >= 32 && c < 0x80 ? (char)c : '?';
        } else if (!*v) return false;
        else out[k++] = *v == 'n' || *v == 't' ? ' ' : *v;
    }
    out[k] = 0;
    return *v == '"' && k;
}
bool maps_name_read(const char *json, const char *ask, const maps_at_t *home, maps_at_t *at)
{
    char name[96], where[192];
    *at = (maps_at_t){ 0 };
    const char *f = json ? member(ws(json), "features") : NULL, *city = strchr(ask, ',');
    if (!f || *f != '[' || !home->ok) return false;
    for (f = ws(f + 1); *f == '{';) {
        const char *p = member(f, "properties"), *c = member(member(f, "geometry"), "coordinates");
        maps_at_t one = { 0 };
        bool good = text(member(p, "feature_type"), name, sizeof(name)) && !strcmp(name, "poi") && text(member(p, "name"), name, sizeof(name)) && maps_name_same(ask, name)
                 && c && *c++ == '[' && number(&c, &one.lon) && *c++ == ',' && number(&c, &one.lat);
        if (good && city) {                                   // its city as the calendar has it
            words_t a, g;
            good = text(member(p, "full_address"), where, sizeof(where)) || text(member(p, "place_formatted"), where, sizeof(where));
            words(&a, city + 1, true);
            words(&g, good ? where : "", true);
            for (int i = 0; i < a.n; i++) good = good && has(&g, a.w[i]);
        }
        one.ok = good && fabs(one.lat) <= 85 && fabs(one.lon) <= 180;
        if (one.ok && maps_near(&one, home, MAPS_NAME_KM)) {
            if (at->ok && !maps_near(at, &one, 1)) { *at = (maps_at_t){ 0 }; return false; }   // two of that name: which one?
            if (!at->ok) *at = one;
        }
        if (!(f = skip(f))) { *at = (maps_at_t){ 0 }; return false; }
        f = ws(f);
        if (*f == ',') f = ws(f + 1);
    }
    if (*f != ']') *at = (maps_at_t){ 0 };
    return at->ok;
}
bool maps_place(const char *name, const char *addr, char *ask, size_t n)
{
    const int nm = (int)strcspn(name, ","), city = (int)strcspn(addr, ",");
    if (!nm || maps_ask(addr) == MAPS_STREET) snprintf(ask, n, "%s", addr);
    else snprintf(ask, n, "%.*s%s%.*s", nm, name, city ? ", " : "", city, addr);   // no street: by its name, in its city
    if (maps_ask(ask) == MAPS_NONE) ask[0] = 0;
    return ask[0] != 0;
}
bool maps_near(const maps_at_t *a, const maps_at_t *b, int km)
{
    if (!a->ok || !b->ok) return false;
    const double y = (a->lat - b->lat) * 111.2, x = (a->lon - b->lon) * 111.2 * cos(a->lat * 0.017453292519943295);
    return x * x + y * y <= (double)km * km;
}
bool maps_url_map(char *out, size_t n, const maps_at_t *at, const char *token)   // without the logo and the makers' names, which the picture has in its corners, out of the round glass: place_card.c and cam_alert.c put them where they are seen
{
    put_t p = { out, out + n, true };
    if (!at->ok) return false;
    raw(&p, API "/styles/v1/mapbox/streets-v12/static/pin-s+C23127(");
    point(&p, at);
    raw(&p, ")/");
    point(&p, at);
    char b[64];
    snprintf(b, sizeof(b), ",14/%dx%d?attribution=false&logo=false&access_token=", MAPS_PIC, MAPS_PIC);
    raw(&p, b);
    raw(&p, token);
    return p.ok;
}
bool maps_url_drive(char *out, size_t n, const maps_at_t *from, const maps_at_t *to, int64_t arrive, const char *token)
{
    put_t p = { out, out + n, true };
    if (!from->ok || !to->ok) return false;
    raw(&p, API "/directions/v5/mapbox/driving/");
    point(&p, from);
    raw(&p, ";");
    point(&p, to);
    char b[48] = "?";
    struct tm tm;
    const time_t t = (time_t)arrive;
    gmtime_r(&t, &tm);
    if (arrive) strftime(b, sizeof(b), "?arrive_by=%Y-%m-%dT%H:%M:%SZ&", &tm);
    raw(&p, b);
    raw(&p, "overview=false&steps=false&notifications=none&access_token=");
    raw(&p, token);
    return p.ok;
}
int maps_drive_read(const char *json)
{
    const char *c = json ? after(json, "code") : NULL, *r = json ? after(json, "routes") : NULL, *d = r && *r == '[' ? after(r, "duration") : NULL;
    double s;
    if (!c || strncmp(c, "\"Ok\"", 4) || !d || !number(&d, &s) || s < 1 || s > 24 * 3600 - 60) return 0;
    return (int)((s + 59) / 60);
}
bool maps_drive_due(int64_t now, int64_t start, int64_t drove)
{
    if (start <= now) return false;
    return !drove || drove > now || (start - now <= MAPS_DRIVE_FROM && now - drove >= MAPS_DRIVE_S);
}
void maps_id(char out[12], int64_t start, const char *ask)
{
    uint64_t h = 14695981039346656037u;
    for (int i = 0; i < 8; i++) h = (h ^ (uint8_t)(start >> (8 * i))) * 1099511628211u;
    for (const char *p = ask; *p; p++) h = (h ^ (uint8_t)*p) * 1099511628211u;
    static const char HEX[] = "0123456789abcdef";
    out[0] = 'm';
    for (int i = 1; i < 11; i++, h >>= 4) out[i] = HEX[h & 15];
    out[11] = 0;
}
int maps_kept_at(const maps_kept_t *k, const char *id)
{
    for (int i = 0; *id && i < MAPS_KEEP; i++) if (!strcmp(k[i].id, id)) return i;
    return -1;
}
int maps_kept_for(const maps_kept_t *k, const char *id, const char *stay)
{
    int to = maps_kept_at(k, id);
    for (int i = 0; to < 0 && i < MAPS_KEEP; i++) if (!k[i].id[0]) to = i;
    if (to >= 0) return to;
    for (int i = 0; i < MAPS_KEEP; i++) if (strcmp(k[i].id, stay) && (to < 0 || k[i].age < k[to].age)) to = i;
    return to;
}
uint32_t maps_kept_age(const maps_kept_t *k)
{
    uint32_t top = 0;
    for (int i = 0; i < MAPS_KEEP; i++) if (k[i].id[0] && k[i].age > top) top = k[i].age;
    return top + 1;
}
bool maps_count(maps_count_t *c, int32_t day, int most)
{
    if (c->day != day || c->n < 0) *c = (maps_count_t){ .day = day };
    if (c->n >= most) return false;
    c->n++;
    return true;
}
const maps_known_t *maps_known(const maps_today_t *t, int32_t day, const char *id)
{
    if (t->form != MAPS_TODAY_FORM || t->day != day || !*id) return NULL;
    for (int i = 0; i < MAPS_KNOWN; i++) if (!strncmp(t->k[i].id, id, sizeof(t->k[i].id))) return &t->k[i];
    return NULL;
}
void maps_know(maps_today_t *t, int32_t day, const maps_known_t *k)
{
    if (t->form != MAPS_TODAY_FORM || t->day != day) { memset(t, 0, sizeof(*t)); t->form = MAPS_TODAY_FORM; t->day = day; }
    const maps_known_t *had = maps_known(t, day, k->id);
    t->k[had ? had - t->k : t->next++ % MAPS_KNOWN] = *k;
}
maps_say_t maps_say(int status) { return status == 200 ? MAPS_OK : status == 401 || status == 403 || status == 429 ? MAPS_STOP : MAPS_WAIT; }
