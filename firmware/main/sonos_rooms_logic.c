// sonos_rooms_logic.h
#include "sonos_rooms_logic.h"
#include "music_logic.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define SAID_MAX 128             // sonos_find.h FIND_ROOM_MAX: what every buffer on the way holds
static const char *const BUT[] = { " but not ", " except for ", " except ", " but ", " without ", " besides ", " other than ",
                                   " apart from ", " minus ", " not ", NULL };
static const char *const AND[] = { ",", " and ", " & ", " + ", " plus ", " including ", " as well as ", " along with ", " with ", " even ", " also ", NULL };
static const char *const BUT_IN[] = { " but including ", " but also ", " but with ", " but even ", NULL };   // these add a room
static const char *const TOO[] = { " too", " as well", " also", NULL };
static const char *const ALL[] = { "everywhere", "everything", "every room", "every speaker", "every one", "all", "all rooms", "all of them",
                                   "all speakers", "all the speakers", "all the rooms", "all of the speakers", "all of the rooms",
                                   "whole house", "the whole house", "all over the house", "everywhere in the house", NULL };

static const char *first(const char *s, const char *const *ws, size_t *len)   // the earliest of ws in s
{
    const char *at = NULL;
    for (; *ws; ws++) {
        const char *p = strstr(s, *ws);
        if (p && (!at || p < at)) { at = p; *len = strlen(*ws); }
    }
    return at;
}
static void trim(char *s)
{
    size_t k = strlen(s), i = 0;
    while (k && (isspace((unsigned char)s[k - 1]) || strchr(".,!?;", s[k - 1]))) s[--k] = 0;
    while (isspace((unsigned char)s[i]) || s[i] == ',') i++;
    memmove(s, s + i, k - i + 1);
}
static const char *skip(const char *s, const char *const *ws)   // past any of these as its first words
{
    for (bool again = true; again;) {
        again = false;
        for (int i = 0; ws[i]; i++) {
            size_t l = strlen(ws[i]);
            if (!strncmp(s, ws[i], l)) { s += l; again = true; }
        }
    }
    return s;
}
static bool is_all(const char *s)
{
    for (int i = 0; ALL[i]; i++) if (!strcmp(s, ALL[i])) return true;
    return false;
}

// one "a|b" list of a kept group. A room that isn't there now is skipped: off, or unplugged
static uint32_t rooms_of(const char *p, const char *end, const char *const *names, int n, int *off)
{
    uint32_t m = 0;
    while (p < end) {
        const char *q = memchr(p, '|', end - p);
        if (!q) q = end;
        uint32_t had = m;
        for (int i = 0; i < n; i++) if (strlen(names[i]) == (size_t)(q - p) && !strncasecmp(names[i], p, q - p)) m |= 1u << i;
        *off += m == had;
        p = q + 1;
    }
    return m;
}
static bool group(const char *said, const char *const *names, int n, const char *groups, uint32_t *m, int *off)
{
    for (const char *p = groups; p && *p;) {
        const char *end = strchr(p, '\n');
        if (!end) end = p + strlen(p);
        size_t k = strcspn(p, "=!\n");
        char name[48];
        if (p[k] == '=' || p[k] == '!') {
            snprintf(name, sizeof(name), "%.*s", (int)k, p);
            if (music_match(said, name) >= 100 && music_match(name, said) >= 100) {   // all of it, both ways
                int gone = 0;
                uint32_t r = rooms_of(p + k + 1, end, names, n, &gone);
                *m = p[k] == '=' ? r : ((1u << n) - 1) & ~r;
                if (p[k] == '=') *off += gone;   // (one left out that isn't there is no loss)
                return true;
            }
        }
        p = *end ? end + 1 : end;
    }
    return false;
}

static sr_t item(const char *s, const char *const *names, int n, const char *groups, uint32_t *m, bool *one, int *off, bool whole)
{
    static const char *const LEAD[] = { "the ", "my ", "in ", "on ", "at ", "all of ", "all ", "everywhere ", "that's ", "that is ", NULL };
    static const char *const ADDS[] = { "including ", "with ", "even ", "also ", "and ", NULL };
    *one = false;
    for (int i = 0; i < n; i++) if (!strcasecmp(s, names[i])) { *m = 1u << i; *one = true; return SR_OK; }
    if (is_all(s)) { *m = (1u << n) - 1; return SR_OK; }
    const char *t = skip(whole ? s : skip(s, ADDS), LEAD);   // (whole: "everywhere including the Den" isn't the Den alone)
    if (is_all(t)) { *m = (1u << n) - 1; return SR_OK; }
    for (int i = 0; i < n; i++) if (!strcasecmp(t, names[i])) { *m = 1u << i; *one = true; return SR_OK; }
    if (group(t, names, n, groups, m, off)) return SR_OK;
    if (whole) return SR_NO_ROOM;               // more than one name in it: never the one room most of it fits
    int best = MUSIC_MATCH_OK - 1, at = -1;
    bool tie = false;
    for (int i = 0; i < n; i++) {
        int v = music_match(t, names[i]);
        if (v > best) { best = v; at = i; tie = false; }
        else if (at >= 0 && v == best) tie = true;   // two fit as well: asked, not guessed
    }
    if (at < 0) return SR_NO_ROOM;
    if (tie) return SR_UNCLEAR;
    *m = 1u << at;
    *one = true;
    return SR_OK;
}
static sr_t list(char *s, const char *const *names, int n, const char *groups, uint32_t *m, bool *one, uint32_t *named, int *off, char *what, size_t wn)
{
    *m = *named = 0;
    int items = 0;
    trim(s);
    size_t len = 0;
    bool more = first(s, AND, &len) != NULL;
    sr_t whole = item(s, names, n, groups, m, one, off, more);   // a room may have an "and" of its own
    if (whole == SR_OK) { *named = *one ? *m : 0; return SR_OK; }
    if (!more) { snprintf(what, wn, "%s", s); return whole; }
    for (char *p = s; p;) {
        char *at = (char *)first(p, AND, &len), *next = at ? at + len : NULL;
        if (at) *at = 0;
        trim(p);
        if (!strncmp(p, "and ", 4)) p += 4;   // "Den, Loft, and Attic"
        for (int i = 0; TOO[i]; i++) {        // "Den too"
            size_t l = strlen(TOO[i]), k = strlen(p);
            if (k > l && !strcmp(p + k - l, TOO[i])) p[k - l] = 0;
        }
        if (*p) {
            uint32_t k = 0;
            sr_t r = item(p, names, n, groups, &k, one, off, false);
            if (r != SR_OK) { snprintf(what, wn, "%s", p); return r; }
            *m |= k;
            if (*one) *named |= k;
            items++;
        }
        p = next;
    }
    if (items != 1) *one = false;
    return items ? SR_OK : SR_NO_ROOM;
}

sr_t sr_pick(const char *said, const char *const *names, int n, const char *groups, sr_pick_t *out)
{
    char s[SAID_MAX + 2] = " ";
    *out = (sr_pick_t){ 0 };
    if (n > 31) n = 31;
    size_t k = 1;
    for (const char *p = said; *p && k < SAID_MAX; p++) s[k++] = (char)tolower((unsigned char)*p);
    s[k] = 0;
    for (int i = 0; BUT_IN[i]; i++) for (char *p; (p = strstr(s, BUT_IN[i]));) { p[0] = ','; memset(p + 1, ' ', strlen(BUT_IN[i]) - 1); }
    if (strlen(said) >= SAID_MAX - 1) { snprintf(out->what, sizeof(out->what), "%.40s", said); return SR_NO_ROOM; }   // full: it may be cut, and part of what they said is a guess
    size_t len = 0;
    uint32_t in = 0, no = 0, named = 0, x2;
    bool one = false, x;
    int gone = 0;
    char *cut = (char *)first(s, BUT, &len);
    if (cut) {
        char *left = cut + len;
        *cut = 0;
        trim(left);
        sr_t r = list(left, names, n, groups, &no, &x, &x2, &gone, out->what, sizeof(out->what));
        if (r != SR_OK) return r;
    }
    trim(s);
    if (!*s && cut) in = (1u << n) - 1;        // "except the den": of all of them
    else {
        sr_t r = list(s, names, n, groups, &in, &one, &named, &out->off, out->what, sizeof(out->what));
        if (r != SR_OK) return r;
    }
    out->want = in & ~no;
    out->named = named & ~no;
    out->one = one && !cut;
    return out->want ? SR_OK : SR_NONE_LEFT;
}

uint32_t sr_ask_first(const char *list, const char *const *names, int n, int *gone)
{
    *gone = 0;
    return rooms_of(list, list + strlen(list), names, n > 31 ? 31 : n, gone);
}
static bool alnum(char c) { return (unsigned char)c < 128 && isalnum((unsigned char)c); }   // (a locale may take half of a curly quote for a letter)
static void letters(char *out, size_t n, const char *s)   // small letters and digits only: "Bunk Room" as "bunkroom"
{
    size_t k = 0;
    for (; *s && k + 1 < n; s++) if (alnum(*s)) out[k++] = (char)tolower((unsigned char)*s);
    out[k] = 0;
}
bool sr_heard(const char *said, const char *name)
{
    char s[520], w[48], b[52];
    letters(s, sizeof(s), said);
    letters(w, sizeof(w), name);
    if (strlen(w) > 5 && strstr(s, w)) return true;   // "bunkroom" too
    size_t k = 1;
    s[0] = ' ';
    for (const char *p = said; *p && k + 2 < sizeof(s); p++) s[k++] = isalnum((unsigned char)*p) ? (char)tolower((unsigned char)*p) : ' ';
    s[k++] = ' ';
    s[k] = 0;
    for (const char *p = name; *p;) {        // else a whole word of it: "bunk" for the Bunk Room; never "room" alone
        size_t l = strcspn(p, " ");
        snprintf(b, sizeof(b), "%.*s", (int)l, p);
        letters(w, sizeof(w), b);
        snprintf(b, sizeof(b), " %s ", w);
        if (*w && strcmp(w, "room") && strcmp(w, "the") && strcmp(w, "speaker") && strcmp(w, "sonos") && strstr(s, b)) return true;
        p += l + (p[l] == ' ');
    }
    return false;
}
// ---- a room added to a group, or taken out of it, in their own words. Read from the group's name on, and only as long as
// every word belongs there: "upstairs, play the Den tapes" or "and the Den is asleep" says nothing (the bridge: where_said)
#define TOKS 130
static bool among(const char *w, const char *const *ws)
{
    for (; *ws; ws++) if (!strcmp(w, *ws)) return true;
    return false;
}
static const char *const W_IN[] = { "including", "includes", "include", "with", "even", "also", "well", "too", NULL };
static const char *const W_OUT[] = { "but", "not", "except", "excluding", "without", "minus", "besides", "than", "apart", "don't", "dont", NULL };
static const char *const W_REST[] = { "and", "plus", "the", "my", "in", "on", "of", "as", "along", "from", "other", "for", "do", "please", "house", "speaker", "speakers",
                                      "room", "rooms", ".", NULL };
static const char *const W_AFTER[] = { "now", "tonight", "today", "thanks", "thank", "at", "while", "until", "puffs", NULL };
static bool ours(const char *w) { return among(w, W_IN) || among(w, W_OUT) || among(w, W_REST); }
static int spelled(const char *const *t, int nt, int at, const char *name)   // how many words from t[at] are name, whole; 0: not it
{
    char w[48], s[64];
    size_t k = 0;
    letters(w, sizeof(w), name);
    for (int i = at; *w && i < nt && k + strlen(t[i]) < sizeof(s); i++) {
        letters(s + k, sizeof(s) - k, t[i]);
        k = strlen(s);
        if (!strcmp(s, w)) return i + 1 - at;
        if (strncmp(s, w, k)) break;
    }
    return 0;
}
static int room_at(const char *const *t, int nt, int at, const char *const *names, int n, int *len)   // which room; -1 none, -2 it could be two
{
    int best = -1;
    *len = 0;
    for (int i = 0; i < n; i++) {
        int l = spelled(t, nt, at, names[i]);
        if (l > *len) { *len = l; best = i; }
    }
    if (best >= 0 || ours(t[at]) || !strcmp(t[at], "sonos")) return best;
    for (int i = 0; i < n; i++)                  // else a word of just one: "bunk"
        for (const char *p = names[i]; *p; p += strcspn(p, " "), p += *p == ' ') {
            char w[48], b[48];
            snprintf(b, sizeof(b), "%.*s", (int)strcspn(p, " "), p);
            letters(w, sizeof(w), b);
            if (*w && !strcmp(w, t[at])) { best = best < 0 || best == i ? i : -2; *len = 1; break; }
        }
    return best;
}
static int group_at(const char *const *t, int nt, int at, const char *groups)   // how many words from t[at] are all the rooms, or a kept group
{
    const char *next = at + 1 < nt ? t[at + 1] : "";
    if (!strcmp(t[at], "everywhere")) return 1;
    if (!strcmp(t[at], "every") && (!strcmp(next, "room") || !strcmp(next, "speaker"))) return 2;
    if (!strcmp(t[at], "whole") && !strcmp(next, "house")) return 2;
    if (!strcmp(t[at], "all")) {
        int i = at + 1;
        while (i < nt && (!strcmp(t[i], "of") || !strcmp(t[i], "the") || !strcmp(t[i], "my") || !strcmp(t[i], "sonos"))) i++;
        if (i < nt && (!strcmp(t[i], "rooms") || !strcmp(t[i], "speakers") || !strcmp(t[i], "them"))) return i + 1 - at;
    }
    for (const char *p = groups; p && *p; p += strcspn(p, "\n"), p += *p == '\n') {
        char name[48];
        snprintf(name, sizeof(name), "%.*s", (int)strcspn(p, "=!\n"), p);
        int l = spelled(t, nt, at, name);
        if (l) return l;
    }
    return 0;
}
static int words(const char *said, char *s, size_t n, const char **t, bool commas)   // its words, "." where a sentence ends ("," too); 0: too long
{
    int nt = 0;
    size_t k = 0;
    if (strlen(said) >= 512) return 0;           // it may be cut
    for (const char *p = said; *p;) {
        unsigned char c = (unsigned char)*p;
        bool in = alnum(*p), stop = strchr(".?!;", c), plus = c == '&' || c == '+', comma = commas && c == ',';
        if (!in && !stop && !plus && !comma) { p++; continue; }
        if (nt == TOKS || k + 5 > n) return 0;
        t[nt++] = s + k;
        if (!in) { k += (size_t)snprintf(s + k, n - k, "%s", stop ? "." : comma ? "," : "and") + 1; p++; continue; }
        for (;;) {
            bool curly = !strncmp(p, "\xE2\x80\x99", 3);   // don\u2019t
            if (!curly && !alnum(*p) && *p != '\'') break;
            if (k + 2 > n) return 0;
            s[k++] = curly ? '\'' : (char)tolower((unsigned char)*p);
            p += curly ? 3 : 1;
        }
        s[k++] = 0;
    }
    return nt;
}
int sr_with(const char *said, const char *const *names, int n, int room, const char *groups)
{
    char s[640];
    const char *t[TOKS];
    int nt = words(said, s, sizeof(s), t, false), res = 0;
    for (int a = 0; a < nt; a++) {
        int i = group_at(t, nt, a, groups);
        if (!i) continue;
        enum { NOTHING, BUT_SAID, OUT_SAID } last = NOTHING;
        bool out = false, joined = false;
        for (i += a; i < nt;) {
            int l, r = room_at(t, nt, i, names, n, &l);
            if (r == -2) break;
            if (r >= 0) {
                const char *next = i + l < nt ? t[i + l] : ".", *two = i + l + 1 < nt ? t[i + l + 1] : "";
                int l2, r2 = i + l < nt ? room_at(t, nt, i + l, names, n, &l2) : -1;
                if (!ours(next) && r2 < 0 && !among(next, W_AFTER)) break;   // "and the Den is asleep"
                bool too = !strcmp(next, "too") || !strcmp(next, "also") || (!strcmp(next, "as") && !strcmp(two, "well"));
                int v = out ? -1 : joined || too ? 1 : 0;
                if (r == room && v) {
                    if (res && res != v) return 0;   // both were said: asked
                    res = v;
                }
                i += l;
                last = NOTHING;
                continue;
            }
            const char *w = t[i++];
            if (!strcmp(w, "and") || !strcmp(w, "plus")) joined = true;
            else if (among(w, W_OUT)) { out = true; last = !strcmp(w, "but") ? BUT_SAID : OUT_SAID; }
            else if (among(w, W_IN)) {           // "but also" and a later "including" add; "not even", "without including" don't
                bool add = last == BUT_SAID || (last != OUT_SAID && (!strncmp(w, "includ", 6) || !strcmp(w, "with")));
                if (out && add) out = false;
                if (!out && strcmp(w, "too")) joined = true;
                if (last == BUT_SAID) last = NOTHING;
            } else if (!among(w, W_REST)) break;
        }
    }
    return res;
}
// ---- only one room asked for, and it is one to ask about first (the bridge: only_said, the same words and the same order)
static const char *const O_NOT[] = { "not", "don't", "dont", "never", "cannot", NULL };
static const char *const O_BUT[] = { "but", "except", "excluding", "without", "minus", "besides", "than", "apart", NULL };
static const char *const O_LEAVE[] = { "leave", "leaving", "skip", "skipping", "avoid", "avoiding", NULL };
static const char *const O_PLAY[] = { "play", "put", "start", "resume", "continue", "move", NULL };
static const char *const O_GLUE[] = { "in", "on", "at", "the", "my", "to", "for", "from", "of", "even", "including", "include", "with", "and", "or", "play", "playing", "start",
                                      "starting", "put", "putting", "it", "this", "music", "anything", "any", "also", "either", "as", "well", "wake", "waking", "bother", "disturb",
                                      "use", "using", "speaker", "speakers", "room", "rooms", ".", ",", NULL };
static const char *const O_WAKE[] = { "wake", "waking", "bother", "bothering", "disturb", "disturbing", NULL };
static const char *const O_LOUD[] = { "loud", "loudly", "louder", NULL };
static const char *const O_TOO[] = { "too", "so", "very", "super", "really", "overly", NULL };
static const char *const O_HOW[] = { "make", "play", "it", "be", "get", "turn", "up", "that", "music", "have", "put", "playing", "go", "going", "anything", "this", "the", NULL };
static const char *const O_THING[] = { "music", "song", "songs", "stuff", "things", "anything", "one", "ones", NULL };
static const char *const O_AT[] = { "in", "on", "at", "to", "into", "through", "inside", "using", "for", NULL };
static const char *const O_SOFT[] = { "please", "just", "and", "but", "instead", "then", "actually", NULL };
static const char *const O_QUIET[] = { "quiet", "silent", "out", "off", "asleep", NULL };
static const char *const O_IS[] = { "is", "isn't", "asleep", "sleeping", "sleeps", NULL };
static bool stops(const char *w) { return !strcmp(w, ".") || !strcmp(w, ","); }
static bool nots(const char *w) { size_t l = strlen(w); return among(w, O_NOT) || (l > 3 && !strcmp(w + l - 3, "n't")); }
static int how_loud(const char *const *t, int nt, int at)   // "not too loud", "don't make it so loud": where it goes on; 0: a no
{
    for (int i = at; i < nt && i < at + 5; i++) {
        bool loud = among(t[i], O_LOUD), too = among(t[i], O_TOO);
        if (loud || too) {
            int next = loud ? i + 1 : i + 2;
            return next < nt && among(t[next], O_THING) ? 0 : next;
        }
        if (!among(t[i], O_HOW)) return 0;
    }
    return 0;
}
int sr_only(const char *said, const char *const *names, int n, int room, const char *groups)
{
    char s[640];
    const char *t[TOKS];
    int nt = words(said, s, sizeof(s), t, true);
    enum { NONE, NOT, BUT, LEAVE, KEEP, NO } kind = NONE;
    bool adj = false, bound = false, wake = false, music = false, pos = false, neg = false, unclear = false;
    for (int i = 0; i < nt;) {
        const char *w = t[i];
        int l, r = room_at(t, nt, i, names, n, &l);
        if (r >= 0) {
            const char *next = i + l < nt ? t[i + l] : ".";
            int b = i - 1;
            while (b >= 0 && (!strcmp(t[b], "the") || !strcmp(t[b], "my"))) b--;
            bool at = b >= 0 && among(t[b], O_AT);
            bool named = at || stops(next) || ours(next) || among(next, W_AFTER) || among(next, O_PLAY);   // (else a title: "den tapes")
            if (r == room) {
                if (among(next, O_IS)) unclear = true;
                else if (kind == NONE) pos |= named;
                else if (kind == KEEP) { if (among(next, O_QUIET)) neg = true; else unclear = true; }
                else if (!adj) { if (kind == BUT && at && !wake) pos = true; else unclear = true; }
                else if (bound || (kind == NO && !music)) unclear = true;   // "not the attic, the den": it could be the one they want
                else neg = true;
            }
            i += l;
            continue;
        }
        i++;
        const char *next = i < nt ? t[i] : ".";
        if (nots(w)) {
            int on = how_loud(t, nt, i);
            if (on) { i = on; kind = NONE; continue; }
            if (i > 1 && !strcmp(t[i - 2], "why")) continue;
            kind = NOT; adj = true; bound = wake = false;
            continue;
        }
        if (!strcmp(w, "no") && !stops(next)) { kind = NO; adj = true; bound = music = wake = false; continue; }
        if (among(w, O_BUT) || (!strcmp(w, "out") && !strcmp(next, "of"))) {
            if (!strcmp(w, "but")) {             // a no after a group, "anywhere", "any room"; else only a word between two others
                bool all = i > 1 && (!strncmp(t[i - 2], "any", 3) || !strncmp(t[i - 2], "every", 5) || among(t[i - 2], (const char *const[]){ "room", "rooms", "speaker", "speakers", "all", "house", NULL }));
                for (int a = 0; a < i - 1 && !all; a++) { int g = group_at(t, nt, a, groups); all = g && a + g == i - 1; }
                if (!all) { if (among(next, O_PLAY)) kind = NONE; continue; }
            }
            kind = BUT; adj = true; bound = wake = false;
            continue;
        }
        if (among(w, O_LEAVE) || !strcmp(w, "keep")) {
            int k = i;
            while (k < nt && (!strcmp(t[k], "the") || !strcmp(t[k], "my") || !strcmp(t[k], "out"))) k++;
            int l2;
            if (k < nt && room_at(t, nt, k, names, n, &l2) >= 0) { kind = !strcmp(w, "keep") ? KEEP : LEAVE; adj = true; bound = wake = false; i = k; }
            else if (kind != NONE) adj = false;
            continue;
        }
        if (kind == NONE) continue;
        if (stops(w)) { bound = true; continue; }
        if (bound && among(w, O_PLAY)) { kind = NONE; continue; }   // "don't stop, play it in the den"
        if (bound && among(w, O_SOFT) && among(next, O_PLAY)) continue;
        if (!strcmp(w, "and") || !strcmp(w, "or")) bound = false;
        if (!strcmp(w, "music") || !strcmp(w, "playing")) music = true;
        if (among(w, O_WAKE)) wake = true;
        if (!among(w, O_GLUE)) adj = false;
    }
    if (nt && (nots(t[nt - 1]) || !strcmp(t[nt - 1], "no"))) unclear = true;   // "in the den, no"
    return neg ? pos ? 0 : -1 : unclear ? 0 : pos;
}
uint32_t sr_group_said(const char *said, const char *const *names, int n, const char *groups)
{
    char s[640];
    const char *t[TOKS];
    int nt = words(said, s, sizeof(s), t, true);
    uint32_t all = 0, one = 0;
    for (int a = 0; a < nt; a++) {
        int g = group_at(t, nt, a, groups);
        if (!g) continue;
        for (int b = a - 1; b >= 0; b--) {       // "not upstairs": nothing of it is sure
            if (nots(t[b]) || among(t[b], O_BUT) || among(t[b], O_LEAVE) || !strcmp(t[b], "no") || (!strcmp(t[b], "out") && !strcmp(t[b + 1], "of"))) return 0;
            if (!among(t[b], O_GLUE) || stops(t[b]) || (b && among(t[b], O_PLAY) && (stops(t[b - 1]) || among(t[b - 1], O_SOFT)))) break;   // "... and play it upstairs"
        }
        uint32_t m = 0;
        char w[96] = "";
        int off = 0;
        for (const char *p = groups; p && *p && !m; p += strcspn(p, "\n"), p += *p == '\n') {
            snprintf(w, sizeof(w), "%.*s", (int)strcspn(p, "=!\n"), p);
            if (spelled(t, nt, a, w) && !group(w, names, n, groups, &m, &off)) m = 0;
        }
        if (!m) all = (1u << n) - 1;
        else if (one && one != m) return 0;      // two of them: asked
        else one = m;
        a += g - 1;
    }
    return one ? one : all;
}
bool sr_yes(const char *said)
{
    static const char *const YES[] = { "yes", "yeah", "yep", "yup", "sure", "ok", "okay", "right", "correct", "exactly", "please", NULL };
    char s[640];
    const char *t[TOKS];
    int nt = words(said, s, sizeof(s), t, false), k = 0;
    for (int i = 0; i < nt; i++) {
        if (nots(t[i]) || !strcmp(t[i], "no") || !strcmp(t[i], "but") || !strcmp(t[i], "wait")) return false;
        k += strcmp(t[i], ".") != 0;
    }
    return k && k <= 6 && among(t[0], YES);
}
bool sr_lets_in(const char *said, const char *list)
{
    static const char *const IN[] = { "include", "includes", "including", "add", "also", "too", "bring", "even", NULL };
    static const char *const NOT[] = { "but", "wait", "later", "without", "except", "is", "are", "was", "were", "does", "did", "do", "what", "what's", "whats", "which",
                                       "who", "who's", "how", "why", "when", "where", "where's", "if", NULL };
    static const char *const REST[] = { "the", "in", "and", "my", "please", "room", ".", NULL };
    char s[640], name[64];
    const char *t[TOKS];
    if (!said || !list || !*list || sr_no(said)) return false;
    if (sr_yes(said)) return true;
    int nt = words(said, s, sizeof(s), t, false);
    if (!nt || nt > 14) return false;
    bool in = false, only = true;                // only: nothing but the rooms' names
    for (int i = 0; i < nt; i++) {
        if (among(t[i], NOT)) return false;
        in |= among(t[i], IN) || (i && !strcmp(t[i], "well") && !strcmp(t[i - 1], "as"));
        only &= among(t[i], REST) || sr_heard(t[i], list);
    }
    if (!in && !only) return false;
    for (const char *p = list; *p;) {
        size_t l = strcspn(p, "|");
        snprintf(name, sizeof(name), "%.*s", (int)l, p);
        if (!sr_heard(said, name)) return false;
        p += l + (p[l] == '|');
    }
    return true;
}
bool sr_no(const char *said)
{
    static const char *const NO[] = { "no", "nope", "nah", "without", "skip", NULL }, *const LEAVE[] = { "leave", "keep", "stay", "stays", NULL };
    char s[640];
    const char *t[TOKS];
    int nt = words(said, s, sizeof(s), t, false);
    bool leave = false;
    for (int i = 0; i < nt; i++) {
        if (among(t[i], NO) || nots(t[i]) || (leave && !strcmp(t[i], "out"))) return true;
        leave |= among(t[i], LEAVE);
    }
    return false;
}
void sr_the_rooms(const char *list, char *out, size_t n)
{
    size_t k = 0;
    out[0] = 0;
    for (const char *p = list; *p && k + 8 < n;) {
        size_t l = strcspn(p, "|");
        const char *next = p + l + (p[l] == '|');
        int w = snprintf(out + k, n - k, "%sthe %.*s", !k ? "" : *next ? ", " : " and ", (int)l, p);
        k = k + (size_t)w < n ? k + (size_t)w : n - 1;
        p = next;
    }
}
void sr_without(char *names, const char *list)
{
    char *to = names;
    for (const char *p = names; *p;) {
        size_t l = strcspn(p, "|");
        bool out = false, more = p[l] == '|';
        for (const char *q = list; *q; q += strcspn(q, "|"), q += *q == '|') out = out || (strcspn(q, "|") == l && !strncasecmp(q, p, l));
        if (!out) {
            if (to != names) *to++ = '|';
            memmove(to, p, l);
            to += l;
        }
        p += l + more;
    }
    *to = 0;
}

bool sr_groups_ok(const char *line)
{
    if (!line || strlen(line) >= SR_GROUPS_MAX) return false;
    for (const char *p = line; *p;) {
        const char *end = strchr(p, '\n');
        if (!end) end = p + strlen(p);
        size_t k = strcspn(p, "=!\n");
        if (!k || k >= 48 || (p[k] != '=' && p[k] != '!') || p + k + 1 >= end) return false;
        p = *end ? end + 1 : end;
    }
    return true;
}
int sr_group_names(const char *groups, char *out, size_t n)
{
    int c = 0;
    size_t k = 0;
    out[0] = 0;
    for (const char *p = groups; p && *p; c++) {
        size_t l = strcspn(p, "=!\n"), e = strcspn(p, "\n");
        if (k + l + 3 > n) break;
        k += (size_t)snprintf(out + k, n - k, "%s%.*s", k ? ", " : "", (int)l, p);
        p += e + (p[e] == '\n');
    }
    return c;
}
