// first_logic.h: no hardware (tests/host/test_first_room.py)
#include "first_logic.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

bool fr_name_ok(const char *name)
{
    const size_t l = name ? strlen(name) : 0;
    return l && l <= FR_NAME_MAX && !strpbrk(name, "|\r\n");
}
static void plain(char *out, size_t n, const char *s, size_t len)   // small letters, a curly apostrophe as the plain one
{
    size_t k = 0;
    for (size_t i = 0; i < len && k + 1 < n; i++) {
        if (i + 2 < len && !strncmp(s + i, "\xE2\x80\x99", 3)) { out[k++] = '\''; i += 2; }
        else out[k++] = (char)tolower((unsigned char)s[i]);
    }
    out[k] = 0;
}
static const char *no_the(const char *s) { return !strncmp(s, "the ", 4) ? s + 4 : s; }
bool fr_find(const char *names, const char *name, char *out, size_t n)
{
    char want[2 * FR_NAME_MAX], one[2 * FR_NAME_MAX];
    if (!name || strlen(name) >= sizeof(want)) return false;
    plain(want, sizeof(want), name, strlen(name));
    if (!*want) return false;
    for (int the = 0; the < 2; the++)                      // (a room can be called "The Den": as it is first)
        for (const char *p = names; *p;) {
            const size_t l = strcspn(p, "|");
            plain(one, sizeof(one), p, l);
            if (l < n && l <= FR_NAME_MAX && *one && (the ? !strcmp(no_the(one), no_the(want)) : !strcmp(one, want))) {
                snprintf(out, n, "%.*s", (int)l, p);
                return true;
            }
            p += l + (p[l] == '|');
        }
    return false;
}
int fr_retry_ms(int fails)
{
    static const int S[] = { 5, 30, 120, 600 };
    return 1000 * S[fails < 1 ? 0 : fails > 4 ? 3 : fails - 1];
}

// ---- the words
static const char *starts(const char *s, const char *const *ws)   // what follows the one it starts with, whole words; or NULL
{
    for (; *ws; ws++) {
        const size_t l = strlen(*ws);
        if (!strncmp(s, *ws, l) && (!s[l] || s[l] == ' ')) return s + l + (s[l] == ' ');
    }
    return NULL;
}
static bool ends(char *s, const char *w)   // ...and then it's off
{
    const size_t l = strlen(s), k = strlen(w);
    if (l <= k || s[l - k - 1] != ' ' || strcmp(s + l - k, w)) return false;
    s[l - k - 1] = 0;
    return true;
}
static bool is(const char *s, const char *const *ws)   // one of them, and nothing after it
{
    const char *q = starts(s, ws);
    return q && !*q;
}
static bool keep(const char *q, char *room, size_t n)   // the room named, without "the" or "my"; false: none, or too long
{
    if (!strncmp(q, "the ", 4) || !strncmp(q, "my ", 3)) q = strchr(q, ' ') + 1;
    if (*q && (size_t)snprintf(room, n, "%s", q) < n) return true;
    if (n) room[0] = 0;
    return false;
}
// Only what asks for it: "music always starts in the den" may be a remark, "turn off the first room lights" is about lights
char fr_route(const char *words, char *room, size_t n)
{
    static const char *const FIRST[] = { "hey", "ok", "okay", "puffs", "please", "can you", "could you", "and", "also", "from now on", "remember to", "remember that",
        "i want you to", "i'd like you to", "actually", "no actually", NULL };
    static const char *const SET[] = { "always start music in", "always start music on", "always start the music in", "always start my music in", "always start playing music in",
        "always start music first in", "always start the music first in", "always start playing in", "always start it in", "i want music to always start in", "i want the music to always start in",
        "i'd like music to always start in", "i'd like the music to always start in", "set the first room to", "make the first room", "change the first room to", NULL };
    static const char *const NOW_ON[] = { "start music in", "start the music in", "start music first in", NULL };   // with "from now on" alone
    static const char *const NO[] = { "no fixed room", "no first room", NULL };
    static const char *const NONE[] = { "forget the first room", "forget the fixed room", "clear the first room", "remove the first room", "turn off the first room", NULL };
    static const char *const DONT[] = { "don't always start music", "don't always start the music", "do not always start music", "do not always start the music", "stop always starting music",
        "stop always starting the music", "stop starting music first", NULL };   // alone, or with "in the den": the caller clears only if that's the room set
    static const char *const IN[] = { "in", "on", "first in", "first on", NULL };
    static const char *const WHICH[] = { "which room does it start in", "which room does it always start in", "which room does music start in", "which room does music always start in", "which room does the music start in",
        "which room does the music always start in", "what room does it start in", "what room does it always start in", "what room does music start in", "what room does music always start in", "what room does the music start in",
        "what room does the music always start in", "where does music start", "where does the music start", "where does music always start", "where does the music always start", "what's the first room", "what is the first room",
        "which room is first", "which room is the first room", "is there a fixed room", "is there a first room", NULL };
    char t[240];
    size_t k = 0;
    if (n) room[0] = 0;
    for (const char *p = words ? words : ""; *p; p++) {     // small letters, one space between, no commas or stops
        char c = (char)tolower((unsigned char)*p);
        if (!strncmp(p, "\xE2\x80\x99", 3)) { c = '\''; p += 2; }
        else if (strchr(",.?!;:\"\n", c)) c = ' ';
        if (c == ' ' && (!k || t[k - 1] == ' ')) continue;
        if (k + 2 > sizeof(t)) return 0;                    // a long talk is no such sentence
        t[k++] = c;
    }
    while (k && t[k - 1] == ' ') k--;
    t[k] = 0;
    char *s = t;
    const char *q;
    bool now_on = false;
    while ((q = starts(s, FIRST))) { now_on |= !strncmp(s, "from now on", 11); s = t + (q - t); }
    do {                                                    // as it is, then without a "first" at its end
        for (bool more = true; more;) {
            more = ends(s, "please") || ends(s, "thanks") || ends(s, "thank you") || ends(s, "by default") || ends(s, "any more") || ends(s, "anymore");
            if (ends(s, "from now on")) more = now_on = true;
        }
        if (is(s, WHICH)) return 'w';
        if (is(s, NONE) || is(s, DONT) || (is(s, NO) && !strchr(words, '?'))) return 'n';   // ("no fixed room?" asks)
    } while (ends(s, "first"));
    if ((q = starts(s, DONT))) return (q = starts(q, IN)) && keep(q, room, n) ? 'n' : 0;
    if (!(q = starts(s, SET)) && now_on) q = starts(s, NOW_ON);
    return q && keep(q, room, n) ? 's' : 0;
}
