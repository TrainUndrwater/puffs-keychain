// forecast_logic.h: Open-Meteo's JSON to a card and words, no hardware (tests/host/test_solo_tools.py)
#include "forecast_logic.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// ---- home
static bool plain(const char *s)   // it goes in one line, split on '|'
{
    for (; *s; s++) if ((unsigned char)*s < 0x20 || *s == '|') return false;
    return true;
}

bool wx_place_set(wx_place_t *p, const char *city, double lat, double lon, const char *tz)
{
    memset(p, 0, sizeof(*p));
    if (!city || !tz || !*tz || !plain(city) || !plain(tz) || strlen(tz) >= sizeof(p->tz)) return false;
    if (!(lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180)) return false;   // (NaN too)
    snprintf(p->city, sizeof(p->city), "%s", city);
    snprintf(p->tz, sizeof(p->tz), "%s", tz);
    p->lat = lat;
    p->lon = lon;
    return p->ok = true;
}

bool wx_place_line(char *out, size_t n, const wx_place_t *p)
{
    int k = p->ok ? snprintf(out, n, "%.2f|%.2f|%s|%s", p->lat, p->lon, p->tz, p->city) : -1;
    if (k > 0 && (size_t)k < n) return true;
    if (n) out[0] = 0;
    return false;
}

bool wx_place_read(wx_place_t *p, const char *line)
{
    memset(p, 0, sizeof(*p));
    char b[160], *e;
    if (!line || strlen(line) >= sizeof(b)) return false;
    strcpy(b, line);
    double lat = strtod(b, &e);
    if (e == b || *e != '|') return false;
    char *s = e + 1;
    double lon = strtod(s, &e);
    if (e == s || *e != '|') return false;
    char *tz = e + 1, *city = strchr(tz, '|');
    if (!city) return false;
    *city++ = 0;
    return wx_place_set(p, city, lat, lon, tz);
}

// ---- the addresses
static void url_escape(char *out, size_t n, const char *s)
{
    size_t k = 0;
    if (!n) return;
    for (; *s && k + 4 < n; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("-_.~", c)) out[k++] = (char)c;
        else k += (size_t)snprintf(out + k, n - k, "%%%02X", c);
    }
    out[k] = 0;
}

int wx_url(char *out, size_t n, const wx_place_t *p)
{
    if (!p->ok) return -1;
    char tz[3 * sizeof(p->tz)];
    url_escape(tz, sizeof(tz), p->tz);
    // only the hours and days used: about 2 KB back (the Mac's own ask is 8);
    // 27: at 8 AM, and 3 h later still, to the end of the coming night (wx_now)
    int k = snprintf(out, n,
                     "https://api.open-meteo.com/v1/forecast?latitude=%.2f&longitude=%.2f"
                     "&current=temperature_2m,weather_code,is_day,wind_speed_10m"
                     "&hourly=temperature_2m,weather_code,precipitation_probability,is_day"
                     "&daily=temperature_2m_max,temperature_2m_min,weather_code,wind_speed_10m_max"
                     "&temperature_unit=fahrenheit&wind_speed_unit=mph&timezone=%s&forecast_days=5&forecast_hours=27",
                     p->lat, p->lon, tz);
    return k > 0 && (size_t)k < n ? k : -1;
}

int wx_town_url(char *out, size_t n, const char *town)
{
    char t[3 * 64];
    if (!town || !*town || strlen(town) >= 64) return -1;
    url_escape(t, sizeof(t), town);
    int k = snprintf(out, n, "https://geocoding-api.open-meteo.com/v1/search?name=%s&count=10&language=en&format=json", t);
    return k > 0 && (size_t)k < n ? k : -1;
}

static void trimmed(char *out, size_t n, const char *s, size_t len)
{
    while (len && (*s == ' ' || *s == '.')) { s++; len--; }
    while (len && strchr(" .?!", s[len - 1])) len--;
    if (len >= n) len = n - 1;
    memcpy(out, s, len);
    out[len] = 0;
}

void wx_town_split(const char *said, char *town, size_t tn, char *region, size_t rn)
{
    const char *c = strchr(said, ',');
    trimmed(town, tn, said, c ? (size_t)(c - said) : strlen(said));
    if (!c) { region[0] = 0; return; }
    const char *e = strchr(++c, ',');   // "Portland, Oregon, USA": the state is enough
    trimmed(region, rn, c, e ? (size_t)(e - c) : strlen(c));
}

// ---- reading JSON in place
static const char *skip_ws(const char *p) { while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++; return p; }
static const char *skip_str(const char *p)   // at its first quote -> past its last (NULL: cut short)
{
    for (p++; *p && *p != '"'; p++) if (*p == '\\' && p[1]) p++;
    return *p ? p + 1 : NULL;
}
static const char *skip_value(const char *p)
{
    p = skip_ws(p);
    if (*p == '"') return skip_str(p);
    if (*p != '{' && *p != '[') { while (*p && !strchr(",]} \n\r\t", *p)) p++; return p; }
    int depth = 0;
    while (p && *p) {
        if (*p == '"') { p = skip_str(p); continue; }
        if (*p == '{' || *p == '[') depth++;
        if ((*p == '}' || *p == ']') && --depth == 0) return p + 1;
        p++;
    }
    return NULL;
}
static const char *get(const char *obj, const char *key)   // the value of an object's own key, or NULL
{
    if (!obj || *(obj = skip_ws(obj)) != '{') return NULL;
    size_t kl = strlen(key);
    for (const char *p = skip_ws(obj + 1); *p == '"';) {
        const char *k = p + 1, *e = skip_str(p);
        if (!e || *(p = skip_ws(e)) != ':') return NULL;
        p = skip_ws(p + 1);
        if ((size_t)(e - 1 - k) == kl && !memcmp(k, key, kl)) return p;
        if (!(p = skip_value(p)) || *(p = skip_ws(p)) != ',') return NULL;
        p = skip_ws(p + 1);
    }
    return NULL;
}
static const char *item(const char *arr, int i)
{
    if (!arr || *(arr = skip_ws(arr)) != '[') return NULL;
    const char *p = skip_ws(arr + 1);
    if (*p == ']') return NULL;
    while (i-- > 0) {
        if (!(p = skip_value(p)) || *(p = skip_ws(p)) != ',') return NULL;
        p = skip_ws(p + 1);
    }
    return p;
}
static bool num(const char *v, double *out)
{
    if (!v || !(*v == '-' || (*v >= '0' && *v <= '9'))) return false;   // null
    *out = strtod(v, NULL);
    return true;
}
static bool str(const char *v, char *out, size_t n)   // its text ("\u" and other escapes: left out)
{
    out[0] = 0;
    if (!v || *v != '"') return false;
    size_t k = 0;
    for (v++; *v && *v != '"'; v++) {
        char c = *v;
        if (c == '\\') {
            c = *++v;
            if (!c) break;
            if (c == 'u') { for (int i = 0; i < 4 && v[1] && v[1] != '"'; i++) v++; continue; }
            if (c != '"' && c != '\\' && c != '/') continue;
        }
        if (k + 1 < n) out[k++] = c;
    }
    size_t i = k;   // cut through a letter: that letter goes
    while (i > 0 && ((unsigned char)out[i - 1] & 0xC0) == 0x80) i--;
    if (i > 0 && (unsigned char)out[i - 1] >= 0xC0) {
        unsigned char lead = (unsigned char)out[i - 1];
        if (k - (i - 1) < (size_t)(lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2)) k = i - 1;
    }
    out[k] = 0;
    return true;
}

bool wx_town_pick(const char *json, const char *region, wx_place_t *out)
{
    memset(out, 0, sizeof(*out));
    const char *all = get(json, "results"), *t;
    for (int i = 0; i < 10 && (t = item(all, i)); i++) {
        char a[48], b[48], c[8], name[48], tz[48];
        str(get(t, "admin1"), a, sizeof(a));
        str(get(t, "country"), b, sizeof(b));
        str(get(t, "country_code"), c, sizeof(c));
        if (*region && strcasecmp(region, a) && strcasecmp(region, b) && strcasecmp(region, c)) continue;
        double lat, lon;
        if (!str(get(t, "name"), name, sizeof(name)) || !num(get(t, "latitude"), &lat) || !num(get(t, "longitude"), &lon)) continue;
        if (!str(get(t, "timezone"), tz, sizeof(tz)) || !*tz) strcpy(tz, "auto");
        if (wx_place_set(out, name, lat, lon, tz)) return true;
    }
    return false;
}

// ---- the card and the words: puffs_forecast.py's code() and build()
static const struct { int code; const char *kind, *words; } CODES[] = {
    { 0, "sun", "Clear" }, { 1, "sun", "Mostly Clear" }, { 2, "partly", "Partly Cloudy" }, { 3, "cloud", "Cloudy" },
    { 45, "fog", "Fog" }, { 48, "fog", "Freezing Fog" },
    { 51, "drizzle", "Light Drizzle" }, { 53, "drizzle", "Drizzle" }, { 55, "drizzle", "Heavy Drizzle" },
    { 56, "sleet", "Freezing Drizzle" }, { 57, "sleet", "Freezing Drizzle" },
    { 61, "rain", "Light Rain" }, { 63, "rain", "Rain" }, { 65, "heavy_rain", "Heavy Rain" },
    { 66, "sleet", "Freezing Rain" }, { 67, "sleet", "Freezing Rain" },
    { 71, "snow", "Light Snow" }, { 73, "snow", "Snow" }, { 75, "snow", "Heavy Snow" }, { 77, "snow", "Snow Grains" },
    { 80, "rain", "Light Showers" }, { 81, "rain", "Showers" }, { 82, "heavy_rain", "Heavy Showers" },
    { 85, "snow", "Snow Showers" }, { 86, "snow", "Heavy Snow Showers" },
    { 95, "storm", "Thunderstorm" }, { 96, "storm", "Thunderstorm, Hail" }, { 99, "storm", "Thunderstorm, Hail" },
};
#define WINDY_MPH 20

static void sky(const char *code, bool day, const char *wind, const char **kind, const char **words)
{
    double c, w;
    *kind = "cloud";
    *words = "Cloudy";
    if (num(code, &c))
        for (size_t i = 0; i < sizeof(CODES) / sizeof(*CODES); i++)
            if (CODES[i].code == (int)c) { *kind = CODES[i].kind; *words = CODES[i].words; }
    bool dry = !strcmp(*kind, "sun") || !strcmp(*kind, "partly") || !strcmp(*kind, "cloud");
    if (dry && num(wind, &w) && w >= WINDY_MPH) { *kind = "wind"; *words = "Windy"; return; }
    if (!day && !strcmp(*kind, "sun")) *kind = "moon";
    if (!day && !strcmp(*kind, "partly")) *kind = "partly_night";
}

static const char *low(const char *s)   // "Partly Cloudy" -> "partly cloudy" (one at a time)
{
    static char b[4][24];
    static int at;
    char *o = b[at = (at + 1) % 4];
    size_t k = 0;
    for (; s[k] && k < sizeof(b[0]) - 1; k++) o[k] = s[k] >= 'A' && s[k] <= 'Z' ? s[k] + 32 : s[k];
    o[k] = 0;
    return o;
}

static int whole(double v) { return (int)nearbyint(v); }   // halves to even, as Python's round()

static const char *weekday(const char *iso)   // "2026-12-22"
{
    static const char *const D[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const int T[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    int y, m, d;
    if (sscanf(iso, "%4d-%2d-%2d", &y, &m, &d) != 3 || m < 1 || m > 12) return "";
    if (m < 3) y--;
    return D[(y + y / 4 - y / 100 + y / 400 + T[m - 1] + d) % 7];
}

typedef struct { char *p; size_t n, k; bool full; } out_t;
static void add(out_t *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void add(out_t *o, const char *fmt, ...)
{
    if (o->full) return;
    va_list a;
    va_start(a, fmt);
    int k = vsnprintf(o->p + o->k, o->n - o->k, fmt, a);
    va_end(a);
    if (k < 0 || o->k + (size_t)k >= o->n) o->full = true;
    else o->k += (size_t)k;
}

bool wx_build(const char *json, const char *city, char *card, size_t cn, char *words, size_t wn)
{
    const char *cur = get(json, "current"), *hourly = get(json, "hourly"), *daily = get(json, "daily");
    char now[24], t[24], place[2 * 48];
    double v, day = 1;
    const char *kind, *cond, *ht = get(hourly, "time"), *dt = get(daily, "time");
    if (!str(get(cur, "time"), now, sizeof(now)) || strlen(now) < 13 || !num(get(cur, "temperature_2m"), &v)) return false;
    int temp = whole(v), h0 = 0, d0 = 0;
    num(get(cur, "is_day"), &day);
    sky(get(cur, "weather_code"), day != 0, get(cur, "wind_speed_10m"), &kind, &cond);
    for (int i = 0; str(item(ht, i), t, sizeof(t)); i++) if (strncmp(t, now, 13) >= 0) { h0 = i; break; }   // this hour
    for (int i = 0; str(item(dt, i), t, sizeof(t)); i++) if (strncmp(t, now, 10) >= 0) { d0 = i; break; }   // today

    size_t k = 0;   // the town, for JSON
    for (const char *p = city; *p && k + 3 < sizeof(place); p++) {
        if (*p == '"' || *p == '\\') place[k++] = '\\';
        if ((unsigned char)*p >= 0x20) place[k++] = *p;
    }
    place[k] = 0;

    out_t c = { card, cn, 0, false }, w = { words, wn, 0, false };
    int hi = 0, lo = 0, days = 0;
    char next[240] = "", week[320] = "";
    out_t nx = { next, sizeof(next), 0, false }, wk = { week, sizeof(week), 0, false }, dl = { 0 };
    char list[240] = "";
    dl.p = list;
    dl.n = sizeof(list);
    for (int j = 1; j < 13; j += 3) {
        double ht2;
        if (!str(item(ht, h0 + j), t, sizeof(t)) || !num(item(get(hourly, "temperature_2m"), h0 + j), &ht2)) break;
        const char *hk, *hw;
        sky(item(get(hourly, "weather_code"), h0 + j), true, NULL, &hk, &hw);
        int h = strlen(t) >= 13 ? atoi(t + 11) : 0;
        add(&nx, "%s%d%s %d\xC2\xB0 %s", nx.k ? ", " : "", h % 12 ? h % 12 : 12, h < 12 ? "AM" : "PM", whole(ht2), low(hw));
    }
    for (int i = 0; i < 5; i++) {
        double mn, mx;
        if (!str(item(dt, d0 + i), t, sizeof(t)) || !num(item(get(daily, "temperature_2m_min"), d0 + i), &mn) ||
            !num(item(get(daily, "temperature_2m_max"), d0 + i), &mx))
            break;
        const char *dk, *dw, *pk, *pw, *code = item(get(daily, "weather_code"), d0 + i);
        sky(code, true, item(get(daily, "wind_speed_10m_max"), d0 + i), &dk, &dw);
        sky(code, true, NULL, &pk, &pw);   // the words say the sky, the icon the wind
        const char *name = strncmp(t, now, 10) ? weekday(t) : "Today";
        if (!i) { hi = whole(mx); lo = whole(mn); }
        if (i < 3) add(&dl, "%s{\"d\":\"%s\",\"k\":\"%s\",\"lo\":%d,\"hi\":%d}", i ? "," : "", name, dk, whole(mn), whole(mx));
        add(&wk, "%s%s %d-%d\xC2\xB0 %s", i ? "; " : "", name, whole(mn), whole(mx), low(pw));
        days++;
    }
    if (!days) return false;
    add(&c, "{\"city\":\"%s\",\"temp\":%d,\"cond\":\"%s\",\"kind\":\"%s\",\"hi\":%d,\"lo\":%d,\"daily\":[%s]}", place, temp, cond,
        kind, hi, lo, list);
    add(&w, "%s: now %d\xC2\xB0" "F and %s, today high %d\xC2\xB0 low %d\xC2\xB0. Coming hours: %s. Next days: %s.", city, temp, low(cond),
        hi, lo, next, week);
    return !c.full && !w.full && !dl.full;
}

// ---- Now's line
#define WX_AHEAD 12                          // hours looked at for a change
enum { WET_NO, WET_RAIN, WET_SNOW };
static int wet(const char *hourly, int i)
{
    double c = 0, p = 0, t = 50;
    num(item(get(hourly, "weather_code"), i), &c);
    num(item(get(hourly, "precipitation_probability"), i), &p);
    num(item(get(hourly, "temperature_2m"), i), &t);
    if ((c >= 71 && c <= 77) || c == 85 || c == 86) return WET_SNOW;
    if (c >= 51) return WET_RAIN;
    return p < 50 ? WET_NO : t <= 32 ? WET_SNOW : WET_RAIN;
}
static int hour_of(const char *iso) { return strlen(iso) >= 13 ? atoi(iso + 11) : 0; }
bool wx_now(const char *json, const char *at, wx_now_t *out)
{
    static const struct { const char *kind, *word; } SAY[] = {
        { "sun", "Sunny" }, { "partly", "Partly cloudy" }, { "fog", "Foggy" }, { "drizzle", "Drizzle" }, { "rain", "Rainy" },
        { "heavy_rain", "Heavy rain" }, { "sleet", "Sleet" }, { "snow", "Snowy" }, { "storm", "Stormy" }, { "wind", "Windy" } };
    memset(out, 0, sizeof(*out));
    double sky_now, light;
    const char *cur = get(json, "current");
    out->code = num(get(cur, "weather_code"), &sky_now) ? (int)sky_now : -1;
    out->is_day = num(get(cur, "is_day"), &light) ? (int)light : -1;
    const char *hourly = get(json, "hourly"), *daily = get(json, "daily"), *ht = get(hourly, "time"), *dt = get(daily, "time");
    const char *kind, *words;
    char t[24];
    if (strlen(at) < 13) return false;
    int h0 = -1, d0 = -1, n = 0;
    for (; str(item(ht, n), t, sizeof(t)); n++) if (h0 < 0 && strncmp(t, at, 13) >= 0) h0 = n;
    for (int i = 0; d0 < 0 && str(item(dt, i), t, sizeof(t)); i++) if (strncmp(t, at, 10) == 0) d0 = i;
    if (h0 < 0 || d0 < 0) return false;

    int was = wet(hourly, h0), turn = -1, to = was;   // the first change
    for (int i = h0 + 1; i < n && i <= h0 + WX_AHEAD && turn < 0; i++) {
        int w = wet(hourly, i);
        if (!was && w) { turn = i; to = w; }
        else if (was && !w && !(i + 1 < n && wet(hourly, i + 1))) { turn = i; to = WET_NO; }   // one dry hour isn't the end
    }
    int now = hour_of(at);
    bool evening = now >= 18, tonight = false;
    if (turn >= 0) {
        str(item(ht, turn), t, sizeof(t));
        tonight = !strncmp(t, at, 10);                // before midnight
        int h = hour_of(t);
        snprintf(out->title, sizeof(out->title), "%s%s at %d %s", (to ? to : was) == WET_SNOW ? "Snow" : "Rain", to ? "" : " stops", h % 12 ? h % 12 : 12, h < 12 ? "AM" : "PM");
    } else if (was) snprintf(out->title, sizeof(out->title), "%s all %s", was == WET_SNOW ? "Snow" : "Rain", evening ? "night" : "day");
    else snprintf(out->title, sizeof(out->title), "Dry today");

    double day = 1, mn = 0, mx = 0;
    int see = turn >= 0 ? turn : was ? h0 : h0 + 3 < n ? h0 + 3 : h0;   // the icon: what's coming
    num(item(get(hourly, "is_day"), see), &day);
    sky(item(get(hourly, "weather_code"), see), day != 0, NULL, &kind, &words);
    int look = turn >= 0 ? to : was;
    bool shows = strcmp(kind, "sun") && strcmp(kind, "moon") && strcmp(kind, "partly") && strcmp(kind, "partly_night") && strcmp(kind, "cloud") && strcmp(kind, "fog");
    if (look && !shows) kind = look == WET_SNOW ? "snow" : "rain";   // wet by its chance alone
    if (!look && shows) kind = "cloud";
    snprintf(out->kind, sizeof(out->kind), "%s", kind);

    const char *code = item(get(daily, "weather_code"), d0 + 1);
    double hi = 0, lo = 0;
    const bool today = num(item(get(daily, "temperature_2m_max"), d0), &hi) && num(item(get(daily, "temperature_2m_min"), d0), &lo);
    const bool next = num(item(get(daily, "temperature_2m_max"), d0 + 1), &mx) && num(item(get(daily, "temperature_2m_min"), d0 + 1), &mn);
    const char *say = "Cloudy";
    if (today) snprintf(out->mid, sizeof(out->mid), "High %d\xC2\xB0, low %d\xC2\xB0", whole(hi), whole(lo));
    if (next) {
        sky(code, true, item(get(daily, "wind_speed_10m_max"), d0 + 1), &kind, &words);
        for (size_t i = 0; i < sizeof(SAY) / sizeof(*SAY); i++) if (!strcmp(SAY[i].kind, kind)) say = SAY[i].word;
    }
    if (evening && next) {
        if (tonight) { snprintf(out->sub, sizeof(out->sub), "%s tomorrow, %d\xC2\xB0", say, whole(mx)); return true; }
        snprintf(out->title, sizeof(out->title), "%s tomorrow", strcmp(kind, "partly") ? say : "Some sun");   // ("Partly cloudy tomorrow" is wider than Now's row)
        snprintf(out->mid, sizeof(out->mid), "High %d\xC2\xB0, low %d\xC2\xB0", whole(mx), whole(mn));
        snprintf(out->kind, sizeof(out->kind), "%s", kind);
    }
    bool any = false;                             // the low from this evening (or now) to 8 in the morning
    double low = 0, v;
    int from = now < 8 || evening ? h0 : h0 + 18 - now;
    for (int i = from; i < n; i++) {
        if (!str(item(ht, i), t, sizeof(t)) || (i > from && hour_of(t) == 9)) break;
        if (num(item(get(hourly, "temperature_2m"), i), &v) && (!any || v < low)) { low = v; any = true; }
    }
    const bool told = *out->mid && any && whole(low) == whole(evening && next ? mn : lo);   // that low is in the line above
    if (told && !evening && next) snprintf(out->sub, sizeof(out->sub), "%s tomorrow, %d\xC2\xB0", say, whole(mx));
    else if (any && !told) snprintf(out->sub, sizeof(out->sub), low <= 45 ? "Cold tonight, %d\xC2\xB0" : "Tonight %d\xC2\xB0", whole(low));
    return true;
}
