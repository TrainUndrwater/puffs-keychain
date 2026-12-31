// recents_logic.h
#include "recents_logic.h"
#include "sonos_parse.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// ---- reading a list where it lies
static const char *str_end(const char *p)   // p on a '"': past its closing one
{
    for (p++; *p && *p != '"'; p++) if (*p == '\\' && p[1]) p++;
    return *p ? p + 1 : p;
}
static const char *val_end(const char *p)   // past one value
{
    if (*p == '"') return str_end(p);
    int deep = 0;
    for (; *p; p++) {
        if (*p == '"') { p = str_end(p) - 1; continue; }
        if (*p == '{' || *p == '[') deep++;
        else if (*p == '}' || *p == ']') { if (!deep) return p; if (!--deep) return p + 1; }
        else if (*p == ',' && !deep) return p;
    }
    return p;
}
static const char *ws(const char *p) { while (*p && isspace((unsigned char)*p)) p++; return p; }
static const char *key_at(const char *obj, const char *key)   // obj on '{': that key's value, or NULL
{
    size_t l = strlen(key);
    for (const char *p = ws(obj + 1); *p == '"';) {
        const char *k = p + 1, *e = str_end(p), *v = ws(e);
        if (*v != ':') return NULL;
        v = ws(v + 1);
        if ((size_t)(e - 1 - k) == l && !strncmp(k, key, l)) return v;
        p = ws(val_end(v));
        if (*p == ',') p = ws(p + 1);
    }
    return NULL;
}
static const char *items(const char *list)   // on the first '{', or NULL
{
    list = list ? ws(list) : "";
    const char *a = *list == '{' ? key_at(list, "items") : NULL;
    if (!a || *a != '[') return NULL;
    a = ws(a + 1);
    return *a == '{' ? a : NULL;
}
static const char *next(const char *item)
{
    const char *p = ws(val_end(item));
    if (*p != ',') return NULL;
    p = ws(p + 1);
    return *p == '{' ? p : NULL;
}
static bool whole(const char *item) { const char *e = val_end(item); return e > item && e[-1] == '}'; }
static bool same_str(const char *a, const char *b, bool fold)   // two raw values, both strings and not empty
{
    if (!a || !b || *a != '"' || *b != '"') return false;
    size_t l = (size_t)(str_end(a) - a);
    if (l <= 2 || l != (size_t)(str_end(b) - b)) return false;
    return fold ? !strncasecmp(a, b, l) : !strncmp(a, b, l);
}
static bool same(const char *a, const char *b)
{
    return same_str(key_at(a, "uri"), key_at(b, "uri"), false) || same_str(key_at(a, "title"), key_at(b, "title"), true);
}
static int64_t num(const char *v) { return v && (isdigit((unsigned char)*v)) ? strtoll(v, NULL, 10) : 0; }

// ---- writing
typedef struct { char *b; size_t n, k; bool ok; } out_t;
static void put(out_t *o, const char *s, size_t l)
{
    if (!o->ok || o->k + l >= o->n) { o->ok = false; return; }
    memcpy(o->b + o->k, s, l);
    o->b[o->k += l] = 0;
}
static void puts_(out_t *o, const char *s) { put(o, s, strlen(s)); }
static void pair(out_t *o, const char *key, const char *v)   // "key": "v", as json.dumps writes it but the letters past ASCII
{
    puts_(o, "\""); puts_(o, key); puts_(o, "\": \"");
    for (; *v; v++) {
        char e[8];
        if (*v == '"' || *v == '\\') { e[0] = '\\'; e[1] = *v; put(o, e, 2); }
        else if ((unsigned char)*v < 0x20) { snprintf(e, sizeof(e), "\\u%04x", *v); puts_(o, e); }
        else put(o, v, 1);
    }
    puts_(o, "\"");
}

bool rl_event(char *body, char *uri, size_t un, char *meta, size_t mn)
{
    uri[0] = meta[0] = 0;
    char *x = strstr(body, "<LastChange>"), *e = x ? strstr(x, "</LastChange>") : NULL;
    if (!e) return false;                       // cut short
    *e = 0;
    x += strlen("<LastChange>");
    sp_unescape(x);
    const char *u = strstr(x, "<r:EnqueuedTransportURI "), *m = strstr(x, "<r:EnqueuedTransportURIMetaData ");
    if (!u || !m || !sp_attr(u, "val", uri, un) || !sp_attr(m, "val", meta, mn)) return false;
    return *uri && *meta && strlen(uri) + 1 < un && strlen(meta) + 1 < mn;
}

static const char *kind(const char *uri, const char *cls)   // puffs_sonos.py kind_of
{
    if (strstr(cls, "album")) return "album";
    if (strstr(cls, "playlist")) return "playlist";
    if (strstr(cls, "adio") || !strncmp(uri, "x-sonosapi-stream:", 18) || !strncmp(uri, "x-sonosapi-radio:", 17) ||
        !strncmp(uri, "x-rincon-mp3radio:", 18) || !strncmp(uri, "aac:", 4) || !strncmp(uri, "hls-radio:", 10)) return "station";
    return strstr(uri, "206calbum") || strstr(uri, ":album:") || strstr(uri, "%3aalbum%3a") ? "album" : "playlist";
}
static uint32_t hash(const char *s) { uint32_t h = 2166136261u; for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u; return h; }

int rl_entry(char *out, size_t n, const rl_new_t *r)
{
    char title[96] = "", who[8], alb[8], art[SP_ART_URL] = "", link[SP_ART_URL + 32] = "", cls[80] = "", id[12], pic[12] = "", rooms[64], t[24];
    sp_didl(r->meta, title, sizeof(title), who, sizeof(who), alb, sizeof(alb), art, sizeof(art));
    sp_text(r->meta, "upnp:class", cls, sizeof(cls));
    sp_device_text(title);
    if (!*title || !*r->uri || !sp_is_music(r->uri)) return 0;
    if (*art && strlen(art) + 1 < sizeof(art)) sp_art_url(link, sizeof(link), art, r->ip);
    snprintf(id, sizeof(id), "p%08x", (unsigned)hash(r->uri));
    if (*link) snprintf(pic, sizeof(pic), "p%08x", (unsigned)hash(link));
    int more = 0;
    for (const char *p = r->group; *p; p++) more += *p == '|';
    if (more) snprintf(rooms, sizeof(rooms), "%.40s + %d", r->room, more);
    else snprintf(rooms, sizeof(rooms), "%.40s", r->room);
    snprintf(t, sizeof(t), "%lld", (long long)r->t);
    const char *kv[][2] = { { "id", id }, { "title", title }, { "kind", kind(r->uri, cls) }, { "service", sp_service(r->uri) }, { "art", pic },
                            { "link", link }, { "ago", "now" }, { "room", r->room }, { "rooms", rooms }, { "uri", r->uri }, { "meta", r->meta },
                            { "group", r->group } };
    out_t o = { out, n, 0, n > 0 };
    puts_(&o, "{");
    for (size_t i = 0; i < sizeof(kv) / sizeof(kv[0]); i++) { pair(&o, kv[i][0], kv[i][1]); puts_(&o, ", "); }
    puts_(&o, "\"playing\": false, \"t\": "); puts_(&o, t); puts_(&o, "}");
    return o.ok ? (int)o.k : 0;
}

bool rl_add(const char *list, const char *entry, char *out, size_t n)
{
    out_t o = { out, n, 0, n > 4 };
    puts_(&o, "{\"items\": [");
    puts_(&o, entry);
    if (!o.ok) return false;
    int c = 1;
    for (const char *p = items(list); p && whole(p) && c < RL_MINE; p = next(p)) {
        size_t l = (size_t)(val_end(p) - p);
        if (same(p, entry)) continue;
        if (o.k + l + 5 >= n) break;
        puts_(&o, ", ");
        put(&o, p, l);
        c++;
    }
    puts_(&o, "]}");
    return o.ok;
}

static void ago(char *o, size_t n, int64_t s)   // puffs_sonos.py ago
{
    int m = s > 0 ? (int)(s / 60) : 0;
    if (m < 1) snprintf(o, n, "now");
    else if (m < 60) snprintf(o, n, "%d min ago", m);
    else if (m < 48 * 60) snprintf(o, n, "%d h ago", m / 60);
    else snprintf(o, n, "%d d ago", m / 1440);
}
static void emit(out_t *o, const char *item, int64_t t, int64_t now, bool still)   // the entry, its "ago" (and "playing") as of now
{
    const char *end = val_end(item), *a = now > 0 && t > 0 ? key_at(item, "ago") : NULL, *p = still ? key_at(item, "playing") : NULL;
    const char *at = item;
    char w[24] = "\"";
    if (a) { ago(w + 1, sizeof(w) - 2, now - t); strcat(w, "\""); }
    for (int i = 0; i < 2; i++) {
        const char *v = i == (a && p && p < a) ? a : p;
        if (!v) continue;
        put(o, at, (size_t)(v - at));
        puts_(o, v == a ? w : "false");
        at = val_end(v);
    }
    put(o, at, (size_t)(end - at));
}

int rl_merge(const char *mac, const char *mine, int64_t now, bool live, int max, char *out, size_t n)
{
    enum { ALL = 40 };
    struct { const char *p; int64_t t; bool on, gone; } e[ALL];
    int c = 0, own = 0, sent = 0;
    for (const char *p = items(mine); p && whole(p) && c < RL_MINE; p = next(p), c++) { e[c].p = p; e[c].t = num(key_at(p, "t")); e[c].on = e[c].gone = false; }
    own = c;
    for (const char *p = items(mac); p && whole(p) && c < ALL; p = next(p), c++) {
        const char *on = key_at(p, "playing");
        e[c].p = p;
        e[c].t = num(key_at(p, "t"));
        e[c].on = live && on && *on == 't';
        e[c].gone = false;
        for (int i = 0; i < own; i++)
            if (!e[i].gone && same(e[i].p, p)) {
                // the Mac heard that same play (its clock and Puffs' may differ a little), or a later one: its entry has the songs too
                if (e[c].on || e[c].t + 120 >= e[i].t) e[i].gone = true;
                else e[c].gone = true;
            }
    }
    out_t o = { out, n, 0, n > 4 };
    const char *room = mac && *ws(mac) == '{' ? key_at(ws(mac), "room") : NULL;
    puts_(&o, "{\"room\": ");
    if (room && *room == '"') put(&o, room, (size_t)(str_end(room) - room));
    else puts_(&o, "\"\"");
    puts_(&o, ", \"items\": [");
    if (!o.ok) return 0;
    while (sent < max) {
        int b = -1;
        for (int i = 0; i < c; i++)   // what plays now, then the newest; no time: as they came, last
            if (!e[i].gone && (b < 0 || e[i].on > e[b].on || (e[i].on == e[b].on && e[i].t > e[b].t))) b = i;
        if (b < 0) break;
        size_t was = o.k;
        if (sent) puts_(&o, ", ");
        emit(&o, e[b].p, e[b].t, now, b >= own && !live);
        if (!o.ok || o.k + 3 >= n) { o.ok = true; o.b[o.k = was] = 0; break; }   // it doesn't fit whole: the list ends before it
        e[b].gone = true;
        sent++;
    }
    puts_(&o, "]}");
    return o.ok ? sent : 0;
}

bool rl_link(const char *list, const char *art, char *out, size_t n)
{
    out[0] = 0;
    size_t l = strlen(art);
    for (const char *p = items(list); l && p && whole(p); p = next(p)) {
        const char *a = key_at(p, "art"), *v = key_at(p, "link");
        if (!a || *a != '"' || !v || *v != '"' || (size_t)(str_end(a) - a) != l + 2 || strncmp(a + 1, art, l)) continue;
        size_t k = 0;
        for (const char *q = v + 1, *e = str_end(v) - 1; q < e; q++) {
            if (*q == '\\' && q + 1 < e) q++;     // a link has no other escapes
            if (k + 1 >= n) { out[0] = 0; return false; }
            out[k++] = *q;
        }
        out[k] = 0;
        return k > 0;
    }
    return false;
}

bool rl_outside(const char *url, char *out, size_t n)
{
    // Apple Music (is1-ssl to is9-ssl, the # is that digit), Spotify, TuneIn, Sonos Radio: the whole name, never its end
    static const char *const HOSTS[] = { "is#-ssl.mzstatic.com", "i.scdn.co", "cdn-profiles.tunein.com", "sonosradio.imgix.net", NULL };
    if (n) out[0] = 0;
    if (strncmp(url, "https://", 8)) return false;
    const char *h = url + 8;
    size_t l = strcspn(h, "/?#");
    if (h[l] != '/' || strspn(h, "abcdefghijklmnopqrstuvwxyz0123456789.-") != l) return false;   // no port, no "name@"
    bool ok = false;
    for (const char *const *w = HOSTS; *w && !ok; w++) {
        size_t k = strlen(*w);
        ok = l == k;
        for (size_t i = 0; ok && i < k; i++) ok = (*w)[i] == '#' ? h[i] >= '1' && h[i] <= '9' : h[i] == (*w)[i];
    }
    if (!ok) return false;
    size_t o = 0;
    for (const char *p = url; *p;) {
        const char *put = NULL;
        if (!strncmp(p, "{w}", 3) || !strncmp(p, "{h}", 3)) put = "300";
        else if (!strncmp(p, "{f}", 3)) put = "jpg";
        if (!put && (*p <= ' ' || *p > '~' || strchr("\"<>\\^`{}|", *p))) return out[0] = 0, false;
        size_t k = put ? 3 : 1;
        if (o + k >= n) return out[0] = 0, false;
        memcpy(out + o, put ? put : p, k);
        o += k;
        p += k;
    }
    out[o] = 0;
    return true;
}
