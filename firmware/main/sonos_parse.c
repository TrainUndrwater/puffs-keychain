// sonos_parse.c: see sonos_parse.h. Plain C on purpose: built here and on the host.
#include "sonos_parse.h"
#include "sonos_test.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>

int sp_soap_body(char *out, size_t n, const char *urn, const char *action, const char *args)
{
    int k = snprintf(out, n,
        "<?xml version=\"1.0\" encoding=\"utf-8\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
        "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:%s xmlns:u=\"%s\">%s</u:%s>"
        "</s:Body></s:Envelope>", action, urn, args ? args : "", action);
    return (k < 0 || (size_t)k >= n) ? -1 : k;
}

int sp_escape(char *out, size_t n, const char *in)
{
    size_t o = 0;
    for (; *in; in++) {
        const char *r = NULL;
        switch (*in) { case '&': r = "&amp;"; break; case '<': r = "&lt;"; break;
                       case '>': r = "&gt;"; break; case '"': r = "&quot;"; break; }
        size_t l = r ? strlen(r) : 1;
        if (o + l + 1 > n) { if (n) out[0] = 0; return -1; }
        if (r) memcpy(out + o, r, l); else out[o] = *in;
        o += l;
    }
    if (n) out[o] = 0;
    return (int)o;
}

void sp_unescape(char *s)
{
    char *w = s;
    while (*s) {
        if (*s == '&') {
            static const struct { const char *e; char c; } E[] = {
                { "&lt;", '<' }, { "&gt;", '>' }, { "&amp;", '&' }, { "&quot;", '"' }, { "&apos;", '\'' } };
            bool done = false;
            for (size_t i = 0; i < sizeof(E) / sizeof(E[0]); i++) {
                size_t l = strlen(E[i].e);
                if (!strncmp(s, E[i].e, l)) { *w++ = E[i].c; s += l; done = true; break; }
            }
            if (!done && s[1] == '#') {
                char *end;
                long v = s[2] == 'x' ? strtol(s + 3, &end, 16) : strtol(s + 2, &end, 10);
                if (*end == ';' && v > 0) {
                    if (v < 0x80) *w++ = (char)v;
                    else if (v < 0x800) { *w++ = (char)(0xC0 | (v >> 6)); *w++ = (char)(0x80 | (v & 0x3F)); }
                    else if (v < 0x10000) { *w++ = (char)(0xE0 | (v >> 12)); *w++ = (char)(0x80 | ((v >> 6) & 0x3F)); *w++ = (char)(0x80 | (v & 0x3F)); }
                    else if (v < 0x110000) {   // an emoji: whole, so sp_device_text drops it cleanly
                        *w++ = (char)(0xF0 | (v >> 18)); *w++ = (char)(0x80 | ((v >> 12) & 0x3F));
                        *w++ = (char)(0x80 | ((v >> 6) & 0x3F)); *w++ = (char)(0x80 | (v & 0x3F));
                    }
                    s = end + 1;
                    done = true;
                }
            }
            if (!done) *w++ = *s++;
        } else *w++ = *s++;
    }
    *w = 0;
}

// the start of <tag> or <tag ...> (not <tagLonger>)
static const char *find_open(const char *xml, const char *tag, const char **content)
{
    size_t l = strlen(tag);
    for (const char *p = xml; (p = strchr(p, '<')); p++) {
        if (!strncmp(p + 1, tag, l) && (p[1 + l] == '>' || p[1 + l] == ' ' || p[1 + l] == '/')) {
            const char *gt = strchr(p, '>');
            if (!gt) return NULL;
            *content = gt[-1] == '/' ? NULL : gt + 1;   // <tag/> has no content
            return p;
        }
    }
    return NULL;
}

int sonos_state(const char *st)
{
    return !strcmp(st, "PLAYING") ? 1 : !strcmp(st, "TRANSITIONING") ? 2 : !strcmp(st, "STOPPED") || !strcmp(st, "PAUSED_PLAYBACK") || !strcmp(st, "NO_MEDIA_PRESENT") ? 0 : -1;
}
bool sp_text(const char *xml, const char *tag, char *out, size_t n)
{
    if (n) out[0] = 0;
    if (!xml) return false;
    const char *c;
    if (!find_open(xml, tag, &c)) return false;
    if (!c) return true;   // empty element
    char close[48];
    snprintf(close, sizeof(close), "</%s>", tag);
    const char *e = strstr(c, close);
    if (!e) return false;
    size_t l = (size_t)(e - c);
    if (l >= n) l = n - 1;   // cut to fit (one line of text on the glass anyway)
    memcpy(out, c, l);
    out[l] = 0;
    sp_unescape(out);
    return true;
}

bool sp_attr(const char *el, const char *name, char *out, size_t n)
{
    if (n) out[0] = 0;
    const char *gt = strchr(el, '>');
    size_t l = strlen(name);
    for (const char *p = el; (p = strstr(p, name)) && (!gt || p < gt); p += l) {
        if (p[-1] != ' ' || p[l] != '=' || p[l + 1] != '"') continue;
        const char *v = p + l + 2, *e = strchr(v, '"');
        if (!e) return false;
        size_t k = (size_t)(e - v);
        if (k >= n) k = n - 1;
        memcpy(out, v, k);
        out[k] = 0;
        sp_unescape(out);
        return true;
    }
    return false;
}

static void host_of(const char *url, char *ip, size_t n)   // "http://1.2.3.4:1400/x" -> "1.2.3.4"
{
    if (n) ip[0] = 0;
    const char *h = strstr(url, "://");
    if (!h) return;
    h += 3;
    size_t k = strcspn(h, ":/");
    if (k >= n) return;
    memcpy(ip, h, k);
    ip[k] = 0;
}

int sp_topology(const char *xml, sp_zone_t *z, int max)
{
    int nz = 0;
    for (const char *g = xml; (g = strstr(g, "<ZoneGroup ")) && nz < max; ) {
        char coord[32], gid[64];
        sp_attr(g, "Coordinator", coord, sizeof(coord));
        sp_attr(g, "ID", gid, sizeof(gid));
        const char *end = strstr(g, "</ZoneGroup>");
        for (const char *m = g; (m = strstr(m + 1, "<ZoneGroupMember ")) && (!end || m < end) && nz < max; ) {
            char inv[4], loc[96], eth[4], air[4];
            sp_attr(m, "Invisible", inv, sizeof(inv));
            if (!strcmp(inv, "1")) continue;   // a sub or a surround: part of its room, not a room
            sp_zone_t *o = &z[nz];
            sp_attr(m, "UUID", o->uuid, sizeof(o->uuid));
            sp_attr(m, "ZoneName", o->name, sizeof(o->name));
            sp_attr(m, "Location", loc, sizeof(loc));
            host_of(loc, o->ip, sizeof(o->ip));
            snprintf(o->coord, sizeof(o->coord), "%s", coord);
            snprintf(o->group, sizeof(o->group), "%s", gid);
            sp_attr(m, "EthLink", eth, sizeof(eth));
            sp_attr(m, "WirelessMode", air, sizeof(air));
            o->wired = !strcmp(eth, "1") && !strcmp(air, "0");   // (a surround or a sub on a cable to its room isn't)
            if (*o->uuid && *o->name && sp_is_ip(o->ip)) nz++;
        }
        g = end ? end : g + 1;
    }
    return nz;
}

int sp_pick_lead(const sp_zone_t *z, int n, const bool *want, const bool *plays, const bool *failed)
{
    int best = -1, top = -1;
    for (int i = 0; i < n; i++) {
        if (!want[i]) continue;
        int v = plays[i] * 8 + !failed[i] * 4 + z[i].wired * 2 + !strcmp(z[i].uuid, z[i].coord);
        if (v > top) { top = v; best = i; }
    }
    return best;
}

void sp_didl(const char *didl, char *title, size_t tn, char *creator, size_t cn,
             char *album, size_t an, char *art, size_t artn)
{
    sp_text(didl, "dc:title", title, tn);
    if (!sp_text(didl, "dc:creator", creator, cn) || !*creator) sp_text(didl, "upnp:artist", creator, cn);
    sp_text(didl, "upnp:album", album, an);
    sp_text(didl, "upnp:albumArtURI", art, artn);
    if (!*title) {   // a radio stream: what's on now
        sp_text(didl, "r:streamContent", title, tn);
    }
}

void sp_art_url(char *out, size_t n, const char *art, const char *ip)
{
    if (!art || !*art) { if (n) out[0] = 0; return; }
    if (art[0] == '/') snprintf(out, n, "http://%s:1400%s", ip, art);
    else snprintf(out, n, "%s", art);
}

void sp_mode_flags(const char *mode, bool *shuffle, const char **repeat)
{
    *shuffle = !strncmp(mode, "SHUFFLE", 7);
    if (!strcmp(mode, "REPEAT_ALL") || !strcmp(mode, "SHUFFLE")) *repeat = "all";
    else if (!strcmp(mode, "REPEAT_ONE") || !strcmp(mode, "SHUFFLE_REPEAT_ONE")) *repeat = "one";
    else *repeat = "off";   // NORMAL, SHUFFLE_NOREPEAT
}

const char *sp_play_mode(bool shuffle, const char *repeat)
{
    bool all = !strcmp(repeat, "all"), one = !strcmp(repeat, "one");
    if (shuffle) return one ? "SHUFFLE_REPEAT_ONE" : all ? "SHUFFLE" : "SHUFFLE_NOREPEAT";
    return one ? "REPEAT_ONE" : all ? "REPEAT_ALL" : "NORMAL";
}

static bool sid_is(const char *uri, const char *key, const char *num)   // sid=12, not sid=123
{
    size_t kl = strlen(key), nl = strlen(num);
    for (const char *p = uri; (p = strstr(p, key)); p += kl)
        if (!strncmp(p + kl, num, nl) && !isdigit((unsigned char)p[kl + nl])) return true;
    return false;
}

bool sp_is_music(const char *uri)
{
    if (!uri || !*uri) return false;
    return strncmp(uri, "x-sonos-htastream:", 18) && strncmp(uri, "x-rincon-stream:", 16);
}
// ht: GetZoneInfo's HTAudioIn: "0" no such input, "21" nothing comes in, "" not known (then the TV is left alone)
bool sp_tv_in_use(const char *uri, const char *ht)
{
    return !strncmp(uri, "x-sonos-htastream:", 18) && strcmp(ht, "0") && strcmp(ht, "21");
}

const char *sp_service(const char *uri)
{
    if (!uri) return "other";
    if (sid_is(uri, "sid=", "204") || sid_is(uri, "sid%3d", "204") || strstr(uri, "Svc52231")) return "apple";
    if (sid_is(uri, "sid=", "12") || sid_is(uri, "sid%3d", "12") || strstr(uri, "Svc3079")) return "spotify";
    return "other";
}

// A refused replay of a music-service link: most often the service's sign-in in Sonos has
// expired (owner, 11 Dec 10:41: Apple Music's had, and every album said 800). False for radio
// (TuneIn) and links with no service, which keep "Couldn't play that on <room>".
bool sp_service_line(const char *uri, char *out, size_t n)
{
    if (n) out[0] = 0;
    if (!uri) return false;
    const char *s = sp_service(uri), *name;
    if (!strcmp(s, "apple")) name = "Apple Music";
    else if (!strcmp(s, "spotify")) name = "Spotify";
    else {
        const char *sid = strstr(uri, "sid=");
        if (!sid) return false;
        int v = atoi(sid + 4);
        if (v == 254 || v == 303 || v == 333 || v <= 0) return false;   // TuneIn and friends: radio
        name = "The music service";
    }
    snprintf(out, n, "%s didn't respond. Sign in again in the Sonos app", name);
    return true;
}

bool sp_ssdp_ip(const char *reply, char *ip, size_t n)
{
    if (n) ip[0] = 0;
    // header names are case-insensitive: LOCATION / Location
    const char *p = reply, *loc = NULL;
    for (; *p; p++)
        if ((p == reply || p[-1] == '\n') && !strncasecmp(p, "LOCATION:", 9)) { loc = p + 9; break; }
    if (!loc) return false;
    bool sonos = false;
    for (p = reply; *p; p++) if (!strncasecmp(p, "sonos", 5)) { sonos = true; break; }
    if (!sonos) return false;
    while (*loc == ' ') loc++;
    char url[96];
    size_t k = strcspn(loc, "\r\n");
    if (k >= sizeof(url)) return false;
    memcpy(url, loc, k);
    url[k] = 0;
    if (!strstr(url, ":1400/")) return false;
    host_of(url, ip, n);
    return sp_is_ip(ip);
}

bool sp_is_ip(const char *s)
{
    int parts = 0, digits = 0, val = 0;
    for (; *s; s++) {
        if (isdigit((unsigned char)*s)) { val = val * 10 + (*s - '0'); if (++digits > 3 || val > 255) return false; }
        else if (*s == '.') { if (!digits) return false; parts++; digits = 0; val = 0; }
        else return false;
    }
    return parts == 3 && digits > 0;
}

void sp_device_text(char *s)
{
    unsigned char *r = (unsigned char *)s, *w = r;
    while (*r) {
        unsigned cp, len;
        if (r[0] < 0x80) { cp = r[0]; len = 1; }
        else if ((r[0] & 0xE0) == 0xC0 && (r[1] & 0xC0) == 0x80) { cp = ((r[0] & 0x1Fu) << 6) | (r[1] & 0x3Fu); len = 2; }
        else if ((r[0] & 0xF0) == 0xE0 && (r[1] & 0xC0) == 0x80 && (r[2] & 0xC0) == 0x80) {
            cp = ((r[0] & 0x0Fu) << 12) | ((r[1] & 0x3Fu) << 6) | (r[2] & 0x3Fu); len = 3;
        } else {   // 4-byte (emoji) or broken: skip the whole sequence
            len = 1;
            while (r[len] && (r[len] & 0xC0) == 0x80) len++;
            r += len;
            continue;
        }
        // exactly what Music's Inter fonts hold, their -r range (27 Dec: a box in place of "’"):
        // ASCII, Latin-1 (é ñ ü ø, no-break space; not the soft hyphen, which Inter has no glyph for), – —, ‘ ’ ‚ ‛ “ ” • …
        bool keep = (cp >= 0x20 && cp < 0x7F) || (cp >= 0xA0 && cp <= 0xFF && cp != 0xAD) || cp == 0x2013 || cp == 0x2014 ||
                    (cp >= 0x2018 && cp <= 0x201D) || cp == 0x2022 || cp == 0x2026;
        if (keep) { memmove(w, r, len); w += len; }
        r += len;
    }
    *w = 0;
}

void sp_fault(const char *xml, char *code, size_t n)
{
    if (!sp_text(xml, "errorCode", code, n)) { if (n) code[0] = 0; }
}

bool sp_queue_alt(const char *uri, const char *meta, int sn_now, int k, char *uri2, size_t un, char *meta2, size_t mn)
{
    if (k < 0 || k > 2) return false;
    static const char *const P = "x-rincon-cpcontainer:";
    size_t pl = strlen(P);
    if (strncmp(uri, P, pl) || !sid_is(uri, "sid=", "204")) return false;   // Apple Music only (seen 11 Dec)
    const char *id = uri + pl;
    // the part after the 8-hex-digit prefix: "album%3a123" / "playlist%3apl.abc"
    if (strlen(id) < 9) return false;
    const char *rest = id + 8;
    const char *key = !strncmp(rest, "album", 5) ? "1004206c" : !strncmp(rest, "playlist", 8) ? "1006206c" : NULL;
    if (!key || !strncmp(id, key, 8)) return false;   // already the queueable form
    size_t rl = strcspn(rest, "?");
    char item[200];
    if (rl + 9 > sizeof(item)) return false;
    snprintf(item, sizeof(item), "%s%.*s", key, (int)rl, rest);
    const char *sn = strstr(id, "sn=");
    int own = sn ? atoi(sn + 3) : -1;
    // the forms in turn: the account in use now, the link's own account, then no account at all
    int sns[2], nsn = 0;
    if (sn_now >= 0) sns[nsn++] = sn_now;
    if (own >= 0 && own != sn_now) sns[nsn++] = own;
    if (k > nsn) return false;
    if (k < nsn) { if ((size_t)snprintf(uri2, un, "%s%s?sid=204&flags=8300&sn=%d", P, item, sns[k]) >= un) return false; }
    else if ((size_t)snprintf(uri2, un, "%s%s", P, item) >= un) return false;
    // the metadata's <item id="..."> -> the new id (its old id is the part of the link before "?")
    char old[200];
    size_t ol = strcspn(id, "?");
    if (ol >= sizeof(old)) return false;
    memcpy(old, id, ol);
    old[ol] = 0;
    const char *at = meta ? strstr(meta, old) : NULL;
    size_t mlen = meta ? strlen(meta) : 0;
    if (!at) {   // nothing to change
        if (mlen >= mn) return false;
        memcpy(meta2, meta ? meta : "", mlen + 1);
        return true;
    }
    size_t il = strlen(item), pre = (size_t)(at - meta);
    if (mlen - ol + il >= mn) return false;
    memcpy(meta2, meta, pre);
    memcpy(meta2 + pre, item, il);
    memcpy(meta2 + pre + il, at + ol, mlen - pre - ol + 1);
    return true;
}

// a JSON string starting at q (just past the opening quote) -> out, escapes undone; returns the end
static const char *json_str(const char *q, char *out, size_t n)
{
    size_t o = 0;
    while (*q && *q != '"') {
        unsigned cp;
        if (*q == '\\' && q[1]) {
            q++;
            switch (*q) {
            case 'n': cp = '\n'; break; case 't': cp = '\t'; break; case 'r': cp = '\r'; break;
            case 'b': cp = '\b'; break; case 'f': cp = '\f'; break;
            case 'u': {
                char h[5] = { 0 };
                for (int i = 0; i < 4 && q[1 + i]; i++) h[i] = q[1 + i];
                cp = (unsigned)strtoul(h, NULL, 16);
                q += strlen(h);
                break;
            }
            default: cp = (unsigned char)*q;
            }
            q++;
            char u[4];
            int ul;
            if (cp < 0x80) { u[0] = (char)cp; ul = 1; }
            else if (cp < 0x800) { u[0] = (char)(0xC0 | (cp >> 6)); u[1] = (char)(0x80 | (cp & 0x3F)); ul = 2; }
            else { u[0] = (char)(0xE0 | (cp >> 12)); u[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); u[2] = (char)(0x80 | (cp & 0x3F)); ul = 3; }
            for (int i = 0; i < ul; i++) if (out && o + 1 < n) out[o++] = u[i];
        } else {
            if (out && o + 1 < n) out[o++] = *q;
            q++;
        }
    }
    if (out && n) out[o] = 0;
    return q;
}

// the value of the next "key": "..." from p (any spaces round the colon): its first char, or NULL
static const char *json_find(const char *p, const char *key, const char *stop)
{
    char k[32];
    snprintf(k, sizeof(k), "\"%s\"", key);
    size_t kl = strlen(k);
    for (; (p = strstr(p, k)) && (!stop || p < stop); p += kl) {
        const char *q = p + kl;
        while (*q == ' ') q++;
        if (*q != ':') continue;
        q++;
        while (*q == ' ') q++;
        if (*q == '"') return q + 1;
    }
    return NULL;
}

bool sp_json_item_str(const char *json, const char *id, const char *key, char *out, size_t n)
{
    if (n) out[0] = 0;
    char got[80];
    for (const char *p = json; (p = json_find(p, "id", NULL)); ) {
        const char *end = json_str(p, got, sizeof(got));
        const char *next = json_find(end, "id", NULL);   // the next item starts there
        if (!strcmp(got, id)) {
            const char *v = json_find(end, key, next);
            if (!v) {   // the key may come before "id" in this item: from the item's "{"
                const char *open = p;
                while (open > json && *open != '{') open--;
                v = json_find(open, key, p);
            }
            if (!v) return false;
            json_str(v, out, n);
            return true;
        }
        p = end;
    }
    return false;
}

void sp_json_drop(char *json, const char *key)
{
    for (char *p = json; (p = (char *)json_find(p, key, NULL)); ) {
        const char *e = json_str(p, NULL, 0);   // the closing quote
        memmove(p, e, strlen(e) + 1);
    }
}

bool sd_follows(const char *coord, const char *leader_uuid) { return !strcmp(coord, leader_uuid); }

bool sd_group_settled(bool joining, const char *room_coord, const char *room_uuid, const char *music_coord)
{
    if (joining) return !strcmp(room_coord, music_coord);
    return !strcmp(room_coord, room_uuid);
}

int sp_vol_cap(int cap)
{
    if (cap <= 0) return SONOS_VOL_MAX;
    return cap > SONOS_VOL_CEIL ? SONOS_VOL_CEIL : cap;
}

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#else
#define EXT_RAM_BSS_ATTR   // the host tests
#endif
EXT_RAM_BSS_ATTR static struct { char name[40]; int cap; } s_caps[SP_CAPS_N];   // PSRAM: read now and then
static int s_ncaps, s_cap_all;   // s_cap_all 0: SONOS_VOL_MAX

bool sp_caps_set(const char *line)
{
    if (!line || !isdigit((unsigned char)*line)) return false;
    char buf[SP_CAPS_N * 48];
    snprintf(buf, sizeof(buf), "%s", line);
    int all = 0, n = 0, cap[SP_CAPS_N];
    const char *name[SP_CAPS_N];
    char *sv = NULL;
    for (char *t = strtok_r(buf, ";", &sv); t; t = strtok_r(NULL, ";", &sv)) {
        char *eq = strrchr(t, '=');
        if (!eq) { if (!all) all = atoi(t); continue; }
        *eq = 0;
        if (n < SP_CAPS_N && *t && atoi(eq + 1) > 0) { name[n] = t; cap[n++] = sp_vol_cap(atoi(eq + 1)); }
    }
    s_ncaps = 0;   // the old list goes first: a reader in between sees every room at the default
    for (int i = 0; i < n; i++) {
        snprintf(s_caps[i].name, sizeof(s_caps[i].name), "%s", name[i]);
        s_caps[i].cap = cap[i];
    }
    s_cap_all = all > 0 ? sp_vol_cap(all) : 0;
    s_ncaps = n;
    return true;
}

int sp_room_cap(const char *room)
{
    for (int i = 0; room && i < s_ncaps; i++) if (!strcasecmp(s_caps[i].name, room)) return s_caps[i].cap;
    return sp_vol_cap(s_cap_all);
}

void sp_vol_plan(const int *cur, const int *caps, int n, int target, int *out)
{
    int want = target * n, sum = 0;
    for (int i = 0; i < n; i++) { out[i] = cur[i]; sum += cur[i]; }
    bool up = want > sum;
    for (int pass = 0; pass <= n; pass++) {   // each pass ends it, or fills one speaker up (or down) for good
        int now = 0, mv[16], nm = 0;
        for (int i = 0; i < n; i++) now += out[i];
        int diff = want - now;
        for (int i = 0; i < n && nm < 16; i++)
            if (up ? (cur[i] < caps[i] && out[i] < caps[i]) : out[i] > 0) mv[nm++] = i;
        if (!diff || (diff > 0) != up || !nm) break;
        int ad = diff < 0 ? -diff : diff, each = ad / nm, extra = ad % nm;
        for (int j = 0; j < nm; j++) {
            int i = mv[j], step = each + (j < extra);
            out[i] = up ? (out[i] + step > caps[i] ? caps[i] : out[i] + step) : (out[i] - step < 0 ? 0 : out[i] - step);
        }
    }
}
void sp_vol_group(const int *base, const bool *still, const int *caps, int n, int target, int from, int *out)
{
    int sum = 0, known = 0, moves = 0, zeros = 0, top = -1;
    for (int i = 0; i < n; i++) {
        out[i] = base[i];
        if (base[i] < 0) continue;
        known++;
        sum += base[i];
        moves += base[i] && !still[i];
        zeros += !base[i] && !still[i];
    }
    if (!known) return;
    if (from < 0) from = (2 * sum + known) / (2 * known);
    if (target == from) return;                  // back where it began: exactly that
    int step = target - from, avg = (2 * sum + known) / (2 * known);
    if (!moves && zeros) {                       // a room at 0 comes back by as much as was asked for, not by what muted ones are at
        if (step < 0) return;
        target = step;
    } else if (step > 0 && from > avg) target -= from - avg;   // it was shown louder than it is by now: up from where it is
    if (!moves) {                                // nothing to be heard: the ones at 0 come back together (all muted: as they always did)
        int cur[16], cp[16], at[16], nv[16], k = 0;
        for (int i = 0; i < n && k < 16; i++)
            if (base[i] >= 0 && (!zeros || (!base[i] && !still[i]))) { cur[k] = base[i]; cp[k] = caps[i]; at[k++] = i; }
        sp_vol_plan(cur, cp, k, target, nv);
        for (int i = 0; i < k; i++) out[at[i]] = nv[i];
        return;
    }
    // no room more than SP_VOL_RISE up, nor twice what the group was asked for (with the others at 0 one room alone would make it up)
    int rise = step > SP_VOL_RISE ? step : 2 * step < SP_VOL_RISE ? 2 * step : SP_VOL_RISE;
    bool up = target * known > sum, moved = false;
    if (up && step < 0) return;                  // turned down, from a number that was too high: never louder for that
    for (int i = 0; i < n; i++) {
        if (base[i] <= 0 || still[i]) continue;
        int v = target <= 0 ? 0 : (2 * base[i] * target * known + sum) / (2 * sum);
        if (up) {
            if (v > caps[i]) v = caps[i];
            if (v > base[i] + rise) v = base[i] + rise;
            if (v < base[i]) v = base[i];        // at or past its limit (the Sonos app): left alone
            if (base[i] < caps[i] && (top < 0 || base[i] > base[top])) top = i;
        } else if (target > 0 && v < 1) v = 1;
        moved |= v != base[i];
        out[i] = v;
    }
    if (up && !moved && top >= 0) out[top]++;   // the loud ones are at their limit, the quiet ones' share is under a point: never stuck
}
int sp_vol_clamp(int v, int cap)
{
    int m = sp_vol_cap(cap);
    return v < 0 ? 0 : v > m ? m : v;
}
int sp_vol_from(int v, int cur, int cap)
{
    int m = sp_vol_cap(cap);
    if (v <= m || cur <= m) return sp_vol_clamp(v, cap);
    return v < cur ? v : cur;   // above the limit already: down from there, never up
}
