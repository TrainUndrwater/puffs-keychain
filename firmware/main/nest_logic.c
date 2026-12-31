// nest_logic.h: no hardware in here
#include "nest_logic.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "cJSON.h"

static const char *str(const cJSON *o, const char *k) { return cJSON_GetStringValue(cJSON_GetObjectItem(o, k)); }
// into a field, whole or not at all: printable, no space (it goes into a header, a path or a form)
static bool take(char *to, size_t n, const char *s)
{
    if (!s || !*s || strlen(s) >= n) return false;
    for (const char *p = s; *p; p++) if (*p <= ' ' || *p == 0x7f || *p == '"' || *p == '\\') return false;
    strcpy(to, s);
    return true;
}

// ---------------------------------------------------------------- the kit
bool nest_kit_read(nest_kit_t *k, const char *json)
{
    memset(k, 0, sizeof(*k));
    cJSON *j = cJSON_Parse(json), *c;
    bool ok = take(k->v, sizeof(k->v), str(j, "v")) && take(k->client, sizeof(k->client), str(j, "client")) &&
              take(k->secret, sizeof(k->secret), str(j, "secret")) && take(k->refresh, sizeof(k->refresh), str(j, "refresh")) &&
              take(k->sub, sizeof(k->sub), str(j, "sub")) && !strncmp(k->sub, "projects/", 9) && strstr(k->sub, "/subscriptions/");
    cJSON_ArrayForEach(c, cJSON_GetObjectItem(j, "cams")) {
        const char *w = str(c, "where");
        if (k->cams >= NEST_CAMS || !take(k->cam[k->cams].device, sizeof(k->cam[0].device), str(c, "device"))) continue;
        if (strncmp(k->cam[k->cams].device, "enterprises/", 12)) continue;
        snprintf(k->cam[k->cams].where, sizeof(k->cam[0].where), "%s", w && *w ? w : "Camera");
        k->cam[k->cams].people_only = cJSON_IsTrue(cJSON_GetObjectItem(c, "people_only"));
        const char *crop = str(c, "crop");
        k->cam[k->cams].side = !crop ? 0 : !strcmp(crop, "right") ? 1 : !strcmp(crop, "left") ? -1 : 0;
        k->cams++;
    }
    cJSON_ArrayForEach(c, cJSON_GetObjectItem(j, "events")) {
        const char *e = cJSON_GetStringValue(c);
        if (e && !strcmp(e, "person")) k->person = true;
        if (e && !strcmp(e, "chime")) k->chime = true;
    }
    k->deliveries_only = cJSON_IsTrue(cJSON_GetObjectItem(j, "deliveries_only"));
    cJSON_Delete(j);
    ok = ok && k->cams && (k->person || k->chime);
    if (!ok) memset(k, 0, sizeof(*k));
    return ok;
}

const char *nest_where(const nest_kit_t *k, const char *device)
{
    for (int i = 0; i < k->cams; i++) if (!strcmp(k->cam[i].device, device)) return k->cam[i].where;
    return "Camera";
}

bool nest_people_only(const nest_kit_t *k, const char *device)
{
    for (int i = 0; i < k->cams; i++) if (!strcmp(k->cam[i].device, device)) return k->cam[i].people_only;
    return false;
}

int nest_crop_x(const nest_kit_t *k, const char *device, int w, int side)
{
    int at = 0;
    for (int i = 0; i < k->cams; i++) if (!strcmp(k->cam[i].device, device)) at = k->cam[i].side;
    return ((w - side) * (1 + at) / 2) & ~1;   // even: two pixels share their colour
}

// ---------------------------------------------------------------- when
bool nest_listen(const nest_when_t *w)
{
    return w->kit && w->wifi && !w->away && w->mac_gone && !w->night && !w->busy && !w->signin_bad;
}

bool nest_light_ok(bool ready, int64_t now, int64_t heard_at, int64_t *try_at, int64_t unheard)
{
    if (!ready) return false;
    if (heard_at && now - heard_at < NEST_HEARD_MS) return true;
    if (*try_at && now - *try_at < NEST_TRY_MS) return true;
    if (unheard < 20000 || (*try_at && now - *try_at < NEST_TRY_EVERY_MS)) return false;
    *try_at = now;
    return true;
}

int nest_backoff_ms(int fails)
{
    int ms = 5000;
    for (int i = 1; i < fails && ms < 300000; i++) ms *= 2;
    return ms < 300000 ? ms : 300000;
}

// ---------------------------------------------------------------- events
int64_t nest_time(const char *s)   // "2026-12-22T21:23:45.123Z", or with +hh:mm
{
    int y, mo, d, h, mi, se, n = 0;
    if (!s || sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d%n", &y, &mo, &d, &h, &mi, &se, &n) != 6 || !n) return 0;
    if (y < 2020 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    s += n;
    if (*s == '.') for (s++; isdigit((unsigned char)*s); s++) {}
    int off = 0, oh, om;
    if (*s == '+' || *s == '-') {
        if (sscanf(s + 1, "%2d:%2d", &oh, &om) != 2) return 0;
        off = (oh * 3600 + om * 60) * (*s == '-' ? -1 : 1);
    } else if (*s != 'Z' && *s != 'z') return 0;
    // days since 1970 (the usual civil calendar sum)
    int yy = y - (mo <= 2), era = yy / 400;
    unsigned yoe = yy - era * 400, doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t days = (int64_t)era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return days * 86400 + h * 3600 + mi * 60 + se - off;
}

bool nest_event_read(nest_event_t *e, const char *json)
{
    memset(e, 0, sizeof(*e));
    cJSON *j = cJSON_Parse(json);
    const cJSON *ru = cJSON_GetObjectItem(j, "resourceUpdate"), *ev;
    const char *session = NULL, *own = str(j, "eventId");
    bool ok = take(e->device, sizeof(e->device), str(ru, "name"));
    bool any = false;
    cJSON_ArrayForEach(ev, cJSON_GetObjectItem(ru, "events")) {
        any = true;
        if (!strcmp(ev->string, "sdm.devices.events.CameraPerson.Person")) e->person = true;
        if (!strcmp(ev->string, "sdm.devices.events.DoorbellChime.Chime")) e->chime = true;
        if (!session) session = str(ev, "eventSessionId");
    }
    // the bridge hashes the same words (parse_event: the session, or the message's own id)
    if (!session || !*session) session = own;
    ok = ok && any && session && *session && strlen(session) < sizeof(e->session);
    if (ok) strcpy(e->session, session);
    e->at = nest_time(str(j, "timestamp"));
    cJSON_Delete(j);
    return ok;
}

bool nest_fresh(const nest_event_t *e, int64_t now) { return !e->at || now - e->at <= NEST_STALE_S; }

void nest_id(const uint8_t sha1[20], char out[12])
{
    out[0] = 'c';
    for (int i = 0; i < 5; i++) snprintf(out + 1 + 2 * i, 3, "%02x", sha1[i]);
}

void nest_plain(char *out, size_t n, const char *where, bool chime)
{
    int k = snprintf(out, n, "%s at the ", chime ? "Doorbell" : "Person");
    for (; *where && k + 1 < (int)n; where++) out[k++] = tolower((unsigned char)*where);
    out[k < (int)n ? k : (int)n - 1] = 0;
}

// ---------------------------------------------------------------- limits
bool nest_may_live(nest_limits_t *l, int cam, int64_t now)
{
    nest_cam_t *c = &l->cam[cam < 0 || cam >= NEST_CAMS ? NEST_CAMS : cam];
    if (c->live_at && now - c->live_at < NEST_LIVE_GAP_MS) return false;
    c->live_at = now;
    return true;
}

bool nest_may_look(nest_limits_t *l, int cam, int64_t now, int day, bool always)
{
    nest_cam_t *c = &l->cam[cam < 0 || cam >= NEST_CAMS ? NEST_CAMS : cam];
    if (l->day != day) { l->day = day; l->looks = 0; }
    if (l->looks >= NEST_DAILY_LOOKS) return false;
    if (!always && c->look_at && now - c->look_at < NEST_COOLDOWN_MS) return false;
    c->look_at = now;
    l->looks++;
    return true;
}

// ---------------------------------------------------------------- the live view's SDP
static bool put(char *out, size_t n, int *k, const char *s, int len)
{
    if (*k + len + 3 > (int)n) return false;
    memcpy(out + *k, s, len);
    memcpy(out + *k + len, "\r\n", 3);
    *k += len + 2;
    return true;
}

int nest_answer_fix(const char *in, char *out, size_t n)
{
    int k = 0, found = 0;
    for (const char *p = in; *p; ) {
        int len = strcspn(p, "\r\n");
        const char *next = p + len + strspn(p + len, "\r\n");
        char line[320];
        bool ok = true;
        if (len && !strncmp(p, "a=candidate:", 12) && len < 280) {
            char rest[280], proto[12] = "", a[24] = "", b[24] = "";
            snprintf(rest, sizeof(rest), "%.*s", len - 12, p + 12);
            // "<foundation> <component> <protocol> ...", or Google's " <component> <protocol> ..."
            char *r = rest;
            bool bare = *r == ' ';
            while (*r == ' ') r++;
            if (sscanf(r, "%23s %23s %11s", a, b, proto) != 3) { p = next; continue; }
            if (!bare && !isdigit((unsigned char)b[0])) bare = true;     // "1 udp 21130..."
            const char *pr = bare ? b : proto;
            if (strcasecmp(pr, "udp")) { p = next; continue; }           // esp_peer talks UDP only here
            int m = bare ? snprintf(line, sizeof(line), "a=candidate:%d %s", ++found, r) : snprintf(line, sizeof(line), "a=candidate:%s", r);
            ok = put(out, n, &k, line, m);
        } else if (!strncmp(p, "m=application ", 14)) {
            int port = 9;
            sscanf(p + 14, "%d", &port);
            // "m=application 9 DTLS/SCTP 5000" and "a=sctpmap:5000 webrtc-datachannel 1024", as RFC 8841 writes them
            if (strstr(p, "webrtc-datachannel") && strstr(p, "webrtc-datachannel") < p + len) ok = put(out, n, &k, p, len);
            else {
                int m = snprintf(line, sizeof(line), "m=application %d UDP/DTLS/SCTP webrtc-datachannel", port ? port : 9);
                ok = put(out, n, &k, line, m);
            }
        } else if (!strncmp(p, "a=sctpmap:", 10)) {
            int sp = 5000;
            sscanf(p + 10, "%d", &sp);
            int m = snprintf(line, sizeof(line), "a=sctp-port:%d", sp);
            ok = put(out, n, &k, line, m);
        } else if (len) ok = put(out, n, &k, p, len);
        if (!ok) return -1;
        p = next;
    }
    return k;
}

static const char *line_after(const char *p) { p = strchr(p, '\n'); return p ? p + 1 : NULL; }
void nest_offer_shape(const char *sdp, char *out, size_t n)
{
    int k = 0;
    out[0] = 0;
    for (const char *p = sdp; p; p = line_after(p)) {
        const char *add = NULL;
        char kind[16];
        if (!strncmp(p, "m=", 2) && sscanf(p, "m=%15[a-z]", kind) == 1) {
            k += snprintf(out + k, k < (int)n ? n - k : 0, "%s%s", k ? ", " : "", kind);
        } else if (!strncmp(p, "a=recvonly", 10)) add = " recvonly";
        else if (!strncmp(p, "a=sendrecv", 10)) add = " sendrecv";
        else if (!strncmp(p, "a=sendonly", 10)) add = " sendonly";
        else if (!strncmp(p, "a=inactive", 10)) add = " inactive";
        if (add && k < (int)n) k += snprintf(out + k, n - k, "%s", add);
        if (k >= (int)n) return;
    }
}
bool nest_offer_ok(const char *sdp)
{
    char s[96];
    nest_offer_shape(sdp, s, sizeof(s));
    size_t n = strlen(sdp);
    return !strncmp(s, "audio recvonly, video recvonly, application", 43) && n && sdp[n - 1] == '\n';
}

// ---------------------------------------------------------------- the picture
void nest_yuyv(const uint8_t *p, int w, int h, int x0, int y0, int cw, int ch, uint8_t *out)
{
    const uint8_t *u = p + w * h, *v = u + (w / 2) * (h / 2);
    x0 &= ~1; y0 &= ~1;
    for (int y = y0; y < y0 + ch; y++) {
        const uint8_t *l = p + y * w + x0, *cu = u + (y / 2) * (w / 2) + x0 / 2, *cv = v + (y / 2) * (w / 2) + x0 / 2;
        for (int x = 0; x < cw; x += 2, out += 4) { out[0] = l[x]; out[1] = *cu++; out[2] = l[x + 1]; out[3] = *cv++; }
    }
}

// ---------------------------------------------------------------- OpenAI's words
static void copy_words(char *to, size_t n, const char *s)   // one line, cut at a whole letter
{
    size_t k = 0;
    for (; s && *s && k + 1 < n; s++) to[k++] = (unsigned char)*s < ' ' ? ' ' : *s;
    if (s && *s) while (k && ((unsigned char)s[0] & 0xc0) == 0x80) { s--; k--; }
    while (k && to[k - 1] == ' ') k--;
    to[k] = 0;
}

bool nest_said_read(nest_said_t *s, const char *json)
{
    memset(s, 0, sizeof(*s));
    cJSON *j = cJSON_Parse(json);
    copy_words(s->line, sizeof(s->line), str(j, "line"));
    copy_words(s->kind, sizeof(s->kind), str(j, "kind"));
    s->package = cJSON_IsTrue(cJSON_GetObjectItem(j, "package"));
    s->nobody = cJSON_IsFalse(cJSON_GetObjectItem(j, "people"));
    s->ok = s->line[0] && s->kind[0];
    cJSON_Delete(j);
    return s->ok;
}

// puffs_cameras.py handle() and decide(), for the case without a face check
nest_verdict_t nest_decide(const nest_said_t *s, bool person, bool chime, bool deliveries_only, bool people_only)
{
    if (people_only && !chime && s->ok && s->nobody) return NEST_TAKE_BACK;   // even a parcel or a van: nobody is there
    if (deliveries_only && !chime && !(s->ok && (s->package || !strcmp(s->kind, "delivery")))) return NEST_TAKE_BACK;
    if (!s->ok) return NEST_GOOGLES_WORDS;
    if (!strcmp(s->kind, "nothing") && !s->package && !chime) return NEST_TAKE_BACK;
    // Google saw a person and the still, seconds later, shows only a car or a cat: Google's words win
    if (person && !s->package && (!strcmp(s->kind, "vehicle") || !strcmp(s->kind, "animal"))) return NEST_GOOGLES_WORDS;
    return NEST_SHOW;
}
