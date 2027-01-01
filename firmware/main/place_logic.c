// The place card's rules (place_logic.h), compiled on the Mac too (tests/host/test_place_card.py).
#include "place_logic.h"
#include <stdio.h>
#include <string.h>

// the value of "key" at the top level: just after its quotes and colon (NULL: absent). The card's JSON is flat but for
// "chips", whose strings never hold a quoted key, and keys are only searched outside strings
static const char *find_key(const char *json, const char *key)
{
    if (!json || !key) return NULL;
    size_t kn = strlen(key);
    bool in = false;
    for (const char *s = json; *s; s++) {
        if (in) {
            if (*s == '\\' && s[1]) s++;
            else if (*s == '"') in = false;
            continue;
        }
        if (*s != '"') continue;
        if (!strncmp(s + 1, key, kn) && s[1 + kn] == '"') {
            const char *v = s + 2 + kn;
            while (*v == ' ') v++;
            if (*v == ':') {
                v++;
                while (*v == ' ') v++;
                return v;
            }
        }
        in = true;
    }
    return NULL;
}

// a JSON string at s (its opening quote) into out; the end (past its closing quote) or NULL
static const char *read_str(const char *s, char *out, size_t n)
{
    if (!s || *s != '"' || !n) return NULL;
    size_t k = 0;
    for (s++; *s && *s != '"'; s++) {
        char c = *s;
        if (c == '\\') {
            s++;
            if (!*s) return NULL;
            switch (*s) {
            case 'n': case 't': case 'r': c = ' '; break;
            case 'u': {
                unsigned v = 0;
                for (int i = 1; i <= 4; i++) {
                    char h = s[i];
                    if (!h) return NULL;
                    v = v * 16 + (unsigned)(h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : 0);
                }
                s += 4;
                c = v >= 32 && v < 127 ? (char)v : '?';
                break;
            }
            default: c = *s;   // \" \\ \/
            }
        }
        if (k + 1 < n) out[k++] = c;
    }
    out[k] = 0;
    return *s == '"' ? s + 1 : NULL;
}

bool place_json_str(const char *json, const char *key, char *out, size_t n)
{
    if (n) out[0] = 0;
    return read_str(find_key(json, key), out, n) != NULL;
}

int place_json_strs(const char *json, const char *key, char *out, size_t each, int most)
{
    int k = 0;
    const char *c = find_key(json, key);
    if (!c || *c != '[') return 0;
    c++;
    while (k < most) {
        while (*c == ' ' || *c == ',') c++;
        if (*c != '"' || !(c = read_str(c, out + k * each, each))) break;
        if (out[k * each]) k++;
    }
    return k;
}

bool place_is_json(const char *json)
{
    const char *v = find_key(json, "place");
    return v && *v == '1';
}

bool place_id_ok(const char *id)
{
    if (!id || (id[0] != 'p' && id[0] != 'm') || strlen(id) != PLACE_ID_MAX) return false;
    for (int i = 1; i < PLACE_ID_MAX; i++)
        if (!((id[i] >= '0' && id[i] <= '9') || (id[i] >= 'a' && id[i] <= 'f'))) return false;
    return true;
}

bool place_parse(const char *json, place_t *p)
{
    memset(p, 0, sizeof(*p));
    if (!place_is_json(json)) return false;
    place_json_str(json, "name", p->name, sizeof(p->name));
    place_json_str(json, "addr", p->addr, sizeof(p->addr));
    place_json_str(json, "drive", p->drive, sizeof(p->drive));
    place_json_str(json, "hours", p->hours, sizeof(p->hours));
    char id[24];
    if (place_json_str(json, "map", id, sizeof(id)) && place_id_ok(id)) strcpy(p->map, id);
    p->nchips = place_json_strs(json, "chips", p->chips[0], sizeof(p->chips[0]), PLACE_CHIPS);
    return p->name[0] || p->addr[0];
}

#define DOT " \xC2\xB7 "   // U+00B7, in Inter 21's Latin-1 range
void place_sub_line(char *out, size_t n, const place_t *p)
{
    place_sub_words(out, n, p->addr, p->drive);
}
void place_sub_words(char *out, size_t n, const char *addr, const char *drive)
{
    snprintf(out, n, "%s%s%s", addr, addr[0] && drive[0] ? DOT : "", drive);
}
void place_drive_words(char *out, size_t n, int min)
{
    if (min <= 0) snprintf(out, n, "%s", "");
    else if (min < 60) snprintf(out, n, "%d min drive", min);
    else if (min % 60) snprintf(out, n, "%d hr %d min drive", min / 60, min % 60);
    else snprintf(out, n, "%d hr drive", min / 60);
}

void place_title(char *out, size_t n, const place_t *p)
{
    snprintf(out, n, "%s%s%s", p->name, p->name[0] && p->addr[0] ? DOT : "", p->addr);
}

// s as a JSON string, cut to max characters (control characters become spaces, non-ASCII is left out)
static bool put_str(char **w, char *end, const char *s, size_t max)
{
    if (*w >= end) return false;
    *(*w)++ = '"';
    for (size_t i = 0; s && s[i] && i < max; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 128) continue;
        if (c < 32) c = ' ';
        if (c == '"' || c == '\\') { if (*w >= end) return false; *(*w)++ = '\\'; }
        if (*w >= end) return false;
        *(*w)++ = (char)c;
    }
    if (*w >= end) return false;
    *(*w)++ = '"';
    return true;
}
static bool put_raw(char **w, char *end, const char *s)
{
    size_t k = strlen(s);
    if (*w + k > end) return false;
    memcpy(*w, s, k);
    *w += k;
    return true;
}

bool place_card_json(char *out, size_t n, const char *name, const char *addr, const char *hours, const char *const *chips, int nchips)
{
    if (!out || n < 16) return false;
    if ((!name || !*name) && (!addr || !*addr)) return false;
    char *w = out, *end = out + n - 1;
    bool ok = put_raw(&w, end, "{\"place\":1,\"name\":") && put_str(&w, end, name ? name : "", PLACE_NAME_MAX - 1) &&
              put_raw(&w, end, ",\"addr\":") && put_str(&w, end, addr ? addr : "", PLACE_ADDR_MAX - 1);
    if (ok && hours && *hours) ok = put_raw(&w, end, ",\"hours\":") && put_str(&w, end, hours, PLACE_SHORT_MAX - 1);
    int k = 0;
    for (int i = 0; ok && chips && i < nchips && k < PLACE_CHIPS; i++) {
        if (!chips[i] || !*chips[i]) continue;
        ok = put_raw(&w, end, k ? "," : ",\"chips\":[") && put_str(&w, end, chips[i], PLACE_CHIP_MAX - 1);
        k++;
    }
    if (ok && k) ok = put_raw(&w, end, "]");
    ok = ok && put_raw(&w, end, "}");
    *w = 0;
    return ok;
}

// ---- the strip's pixels
size_t place_top_bytes(int r) { return (size_t)PLACE_MAP_W * r * 3; }
size_t place_body_bytes(int r) { return (size_t)PLACE_MAP_W * (PLACE_MAP_H - r) * 2; }

uint8_t place_corner_a(int x, int y, int r)
{
    if (y >= r || r <= 0) return 255;
    float cx;
    if (x < r) cx = (float)r;
    else if (x >= PLACE_MAP_W - r) cx = (float)(PLACE_MAP_W - r);
    else return 255;
    int in = 0;
    for (int sy = 0; sy < 4; sy++)
        for (int sx = 0; sx < 4; sx++) {
            float px = x + (sx + 0.5f) / 4, py = y + (sy + 0.5f) / 4;
            float dx = px - cx, dy = py - r;
            if (dx * dx + dy * dy <= (float)r * r || (x < r ? px > cx : px < cx) || py > r) in++;
        }
    return (uint8_t)(in * 255 / 16);
}

void place_top_alpha(uint8_t *top, int r)
{
    uint8_t *a = top + (size_t)PLACE_MAP_W * r * 2;
    for (int y = 0; y < r; y++)
        for (int x = 0; x < PLACE_MAP_W; x++) a[(size_t)y * PLACE_MAP_W + x] = place_corner_a(x, y, r);
}

void place_put_row(uint8_t *top, uint8_t *body, int r, int y, const uint16_t *line)
{
    if (y < 0 || y >= PLACE_MAP_H || !line) return;
    if (y < r) { if (top) memcpy(top + (size_t)y * PLACE_MAP_W * 2, line, PLACE_MAP_W * 2); }
    else if (body) memcpy(body + (size_t)(y - r) * PLACE_MAP_W * 2, line, PLACE_MAP_W * 2);
}

void place_foot_alpha(uint8_t *top, int r, int foot)
{
    uint8_t *a = top + (size_t)PLACE_MAP_W * r * 2;
    for (int y = 0; y < r; y++)
        for (int x = 0; x < PLACE_MAP_W; x++) a[(size_t)y * PLACE_MAP_W + x] = place_corner_a(x, r - 1 - y + foot, r);
}
void place_put_foot_row(uint8_t *top, uint8_t *body, int r, int y, const uint16_t *line)
{
    if (y < 0 || y >= PLACE_MAP_H || !line) return;
    const int up = PLACE_MAP_H - r;
    uint8_t *to = y >= up ? top : body;
    if (to) memcpy(to + (size_t)(y >= up ? y - up : y) * PLACE_MAP_W * 2, line, PLACE_MAP_W * 2);
}

size_t place_dir_url(char *out, size_t n, const char *addr)
{
    static const char hex[] = "0123456789ABCDEF";
    if (!out || n == 0) return 0;
    out[0] = 0;
    while (addr && (*addr == ' ' || *addr == '\t')) addr++;
    if (!addr || !*addr) return 0;
    size_t k = (size_t)snprintf(out, n, "https://maps.apple.com/?daddr=");
    for (const unsigned char *s = (const unsigned char *)addr; *s; s++) {
        unsigned char c = *s;
        bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~';
        if (k + (plain ? 1 : 3) >= n) { out[0] = 0; return 0; }
        if (plain) out[k++] = (char)c;
        else { out[k++] = '%'; out[k++] = hex[c >> 4]; out[k++] = hex[c & 15]; }
    }
    out[k] = 0;
    return k;
}

int place_qr_side(int modules, int target, int *scale)
{
    int all = modules + 4;   // 2 modules of quiet zone each side
    int s = all > 0 ? target / all : 0;
    if (scale) *scale = s;
    return s >= 2 ? all * s : 0;
}
