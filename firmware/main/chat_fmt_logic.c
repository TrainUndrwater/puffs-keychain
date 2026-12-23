// chat_fmt_logic.h: no LVGL (tests/host/test_chat_fmt.py)
#include "chat_fmt_logic.h"
#include <string.h>

static const char BULLET[] = "\xE2\x80\xA2";   // in the chat's Inter fonts

static bool is_sp(char c) { return c == ' ' || c == '\t' || c == '\r'; }

// one line's words into out, with ** and ` taken out; returns the length written
static size_t clean(char *out, const char *s, size_t n)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '*' && i + 1 < n && s[i + 1] == '*') { i++; continue; }
        if (s[i] == '`') continue;
        out[o++] = s[i];
    }
    while (o && is_sp(out[o - 1])) o--;
    return o;
}

static size_t words(const char *s, size_t n)
{
    size_t w = 0;
    for (size_t i = 0; i < n; i++)
        if (s[i] != ' ' && (i == 0 || s[i - 1] == ' ')) w++;
    return w;
}

size_t cf_parse(const char *in, char *buf, size_t bufn, cf_line_t *lines, size_t maxl)
{
    size_t nl = 0, o = 0;
    if (!in || !buf || !bufn || !maxl) return 0;
    for (const char *p = in; *p;) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        const char *s = p;
        p += n + (e ? 1 : 0);
        while (n && is_sp(*s)) { s++; n--; }
        while (n && is_sp(s[n - 1])) n--;
        if (!n) continue;
        cf_line_t L = { .kind = CF_PLAIN };
        size_t skip = 0;
        if (s[0] == '#') {                                   // "## Steps"
            while (skip < n && s[skip] == '#') skip++;
            L.kind = CF_HEAD;
        } else if (n > 2 && (s[0] == '-' || s[0] == '*') && s[1] == ' ') {
            L.kind = CF_BULLET;
            skip = 2;
        } else if (n > 4 && !memcmp(s, BULLET, 3) && s[3] == ' ') {
            L.kind = CF_BULLET;
            skip = 4;
        } else {
            size_t d = 0;
            while (d < n && d < 3 && s[d] >= '0' && s[d] <= '9') d++;
            if (d && d + 2 <= n && (s[d] == '.' || s[d] == ')') && s[d + 1] == ' ') {
                L.kind = CF_NUM;
                memcpy(L.mark, s, d);
                L.mark[d] = '.';
                skip = d + 2;
            }
        }
        if (L.kind == CF_BULLET) memcpy(L.mark, BULLET, sizeof(BULLET));
        while (skip < n && s[skip] == ' ') skip++;
        s += skip;
        n -= skip;
        if (!n) continue;
        // a whole line in ** **, or a short "Ingredients:" line, is a heading too
        if (L.kind == CF_PLAIN && n > 4 && n <= CF_HEAD_MAX + 4 && !strncmp(s, "**", 2) && !strncmp(s + n - 2, "**", 2) &&
            !memchr(s + 2, '*', n - 4))
            L.kind = CF_HEAD;
        if (L.kind == CF_PLAIN && n > 1 && n <= CF_HEAD_MAX && s[n - 1] == ':' && words(s, n) <= 3) L.kind = CF_HEAD;
        if (nl == maxl) {                                    // too many lines: the rest goes on in the last one
            cf_line_t *last = &lines[nl - 1];
            if (o + 1 + n + 1 > bufn) break;
            buf[o - 1] = ' ';                                // its NUL becomes a space
            size_t k = clean(buf + o, s, n);
            last->len = (uint16_t)(last->len + 1 + k);
            o += k;
            buf[o++] = 0;
            continue;
        }
        if (o + n + 1 > bufn) break;
        L.at = (uint16_t)o;
        L.len = (uint16_t)clean(buf + o, s, n);
        if (L.kind == CF_HEAD && L.len && buf[o + L.len - 1] == ':') L.len--;   // "Ingredients:" shows as "Ingredients"
        o += L.len;
        buf[o++] = 0;
        lines[nl++] = L;
    }
    // a short line with no full stop just before a list is that list's heading ("Ingredients")
    for (size_t i = 0; i + 1 < nl; i++) {
        cf_line_t *L = &lines[i];
        char end = L->len ? buf[L->at + L->len - 1] : 0;
        if (L->kind == CF_PLAIN && (lines[i + 1].kind == CF_BULLET || lines[i + 1].kind == CF_NUM) && L->len &&
            L->len <= CF_HEAD_MAX && !strchr(".!?,;", end) && words(buf + L->at, L->len) <= 3)
            L->kind = CF_HEAD;
    }
    for (size_t i = 0; i < nl; i++) buf[lines[i].at + lines[i].len] = 0;
    return nl;
}

bool cf_structured(const cf_line_t *lines, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (lines[i].kind != CF_PLAIN) return true;
    return false;
}

void cf_strip(char *s)
{
    char *w = s;
    bool start = true;
    for (char *r = s; *r; r++) {
        if (start) {   // "## " at a line's start
            char *h = r;
            while (*h == '#') h++;
            if (h > r && (*h == ' ' || !*h)) { r = *h ? h : h - 1; if (!*h) break; continue; }
        }
        start = *r == '\n';
        if (*r == '*' && r[1] == '*') { r++; continue; }
        if (*r == '`') continue;
        *w++ = *r;
    }
    *w = 0;
}
