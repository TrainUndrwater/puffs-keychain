// live_tools_logic.h: no hardware (tests/host/test_solo_tools.py, tests/host/test_call_no_mac.py)
#include "live_tools_logic.h"
#include "vnotes_logic.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

lt_kind_t lt_kind(const char *name)
{
    if (name && !strcmp(name, "weather")) return LT_WEATHER;
    if (name && !strcmp(name, "music")) return LT_MUSIC;
    if (name && !strcmp(name, "show_text")) return LT_TEXT;
    if (name && !strcmp(name, "show_place")) return LT_PLACE;
    if (name && !strcmp(name, "voice_note")) return LT_VNOTE;
    return LT_NONE;
}

static bool id_ok(const char *id)
{
    static const char OK[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";
    size_t il = id ? strlen(id) : 0;
    return il && il <= LT_CALL_ID_MAX && strspn(id, OK) == il;
}

// head, then text escaped, then tail. false: no room
static bool event(char *out, size_t n, const char *head, const char *text, const char *tail)
{
    int k = snprintf(out, n, "%s", head);
    if (k < 0 || (size_t)k >= n) return false;
    size_t o = (size_t)k, tl = strlen(tail);
    for (const char *p = text; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (o + 2 + tl + 1 > n) return false;
        if (c == '"' || c == '\\') out[o++] = '\\';
        out[o++] = c < 0x20 ? ' ' : (char)c;
    }
    memcpy(out + o, tail, tl + 1);
    return true;
}

bool lt_output(char *out, size_t n, const char *call_id, const char *text)
{
    char head[160];
    if (!id_ok(call_id) || !text) return false;
    snprintf(head, sizeof(head), "{\"type\":\"response.item.create\",\"item\":{\"type\":\"function_call_output\",\"call_id\":\"%s\",\"output\":\"",
             call_id);
    return event(out, n, head, text, "\"}}");
}

bool lt_commentary(char *out, size_t n, const char *delegation_id, const char *text)
{
    char head[160];
    if (!id_ok(delegation_id) || !text) return false;
    snprintf(head, sizeof(head), "{\"type\":\"session.commentary.append\",\"delegation_id\":\"%s\",\"content\":\"", delegation_id);
    return event(out, n, head, *text ? text : "I couldn't find that.", "\"}");
}

// ---- which of Puffs' tools your words are for
static void lower(char *out, size_t n, const char *in)
{
    size_t k = 0;
    for (; in[k] && k + 1 < n; k++) out[k] = (char)tolower((unsigned char)in[k]);
    out[k] = 0;
}

static const char *word(const char *s, const char *w)   // where w starts as whole words in s, or NULL
{
    size_t wl = strlen(w);
    for (const char *p = strstr(s, w); p; p = strstr(p + 1, w))
        if ((p == s || !isalnum((unsigned char)p[-1])) && !isalnum((unsigned char)p[wl])) return p;
    return NULL;
}

static bool any(const char *s, const char *const *ws)
{
    for (; *ws; ws++) if (word(s, *ws)) return true;
    return false;
}

static void tail(char *out, size_t n, const char *from)   // from here to the end of the sentence, trimmed
{
    while (*from == ' ') from++;
    size_t k = strcspn(from, ".?!,;");
    if (k >= n) k = n - 1;
    memcpy(out, from, k);
    out[k] = 0;
    while (k && out[k - 1] == ' ') out[--k] = 0;
}

static const char *const MAC_ONLY[] = { "mail", "email", "emails", "e-mail", "inbox", "calendar", "meeting", "meetings",
    "appointment", "schedule", "camera", "cameras", "video", "doorbell", "note", "notes", "list", "lists", "remind",
    "reminder", "remember", "contact", "contacts", "phone number", "address", "birthday", "watch", "draft", "send", NULL };
static const char *const MUSIC[] = { "music", "song", "songs", "track", "play", "playing", "pause", "resume", "skip",
    "louder", "quieter", "softer", "volume", "sonos", "speaker", "speakers", "playlist", "album", "turn it up",
    "turn it down", NULL };
static const char *const WEATHER[] = { "weather", "forecast", "rain", "raining", "rainy", "snow", "snowing", "temperature",
    "umbrella", "sunny", "windy", "how hot", "how cold", "how warm", "degrees", NULL };
static const char *const WHEN[] = { "today", "tonight", "tomorrow", "this", "next", "right", "now", "please", "later", NULL };

static void music(const char *s, lt_route_t *r)
{
    static const char *const PAUSE[] = { "pause", "stop the music", "stop playing", "stop it", NULL };
    static const char *const NEXT[] = { "skip", "next", NULL };
    static const char *const PREV[] = { "previous", "go back", "last song", NULL };
    static const char *const UP[] = { "louder", "turn it up", "volume up", "turn up", NULL };
    static const char *const DOWN[] = { "quieter", "softer", "turn it down", "volume down", "turn down", NULL };
    static const char *const NOW[] = { "what's playing", "what is playing", "what song", "what's on", NULL };
    static const char *const ROOM[] = { " in the ", " on the ", NULL };
    const char *p;
    strcpy(r->a, "now");
    if (any(s, NOW)) return;
    if (any(s, PAUSE)) { strcpy(r->a, "pause"); return; }
    if (any(s, PREV)) { strcpy(r->a, "previous"); return; }
    if (any(s, NEXT)) { strcpy(r->a, "next"); return; }
    if (any(s, UP)) { strcpy(r->a, "louder"); return; }
    if (any(s, DOWN)) { strcpy(r->a, "quieter"); return; }
    if ((p = word(s, "volume"))) {
        while (*p && !isdigit((unsigned char)*p)) p++;
        if (*p) { strcpy(r->a, "volume"); r->v = atoi(p) > 100 ? 100 : atoi(p); return; }
    }
    if ((p = word(s, "play")) || (p = word(s, "resume"))) {
        strcpy(r->a, "play");
        if (!strncmp(p, "play", 4)) tail(r->c, sizeof(r->c), p + 4);
        for (const char *const *w = ROOM; *w; w++) {
            char *at = strstr(r->c, *w);
            if (at) { tail(r->b, sizeof(r->b), at + strlen(*w)); *at = 0; }
        }
        if (!strcmp(r->c, "something") || !strcmp(r->c, "music") || !strcmp(r->c, "it") || !strcmp(r->c, "some music")) r->c[0] = 0;
    }
}

bool lt_cancels(const char *words)
{
    static const char *const NOT[] = { "never mind", "nevermind", "cancel", "don't play", "dont play", "do not play",
        "don't start", "dont start", "forget it", "forget the music", NULL };
    char s[400];
    lower(s, sizeof(s), words ? words : "");
    return any(s, NOT);
}

lt_kind_t lt_route(const char *words, bool draw, lt_route_t *r)
{
    char s[400];
    *r = (lt_route_t){ .kind = LT_NONE };
    lower(s, sizeof(s), words ? words : "");
    const char *p;
    if (draw) r->kind = LT_DRAW;             // "draw the weather" is a drawing (draw_logic.h)
    else if (vn_wants_note(words)) r->kind = LT_VNOTE;   // before the Mac's own words: "voice note" has "note" in it
    else if (any(s, MAC_ONLY)) r->kind = LT_MAC_ONLY;
    else if (any(s, MUSIC)) { r->kind = LT_MUSIC; music(s, r); }
    else if (any(s, WEATHER)) {
        r->kind = LT_WEATHER;                // home, unless they named a town: "in Paris, Texas" is one place
        if ((p = word(s, "in")) && strncmp(p + 2, " the ", 5)) {
            const char *from = words + (p - s) + 2;   // its letters as said
            while (*from == ' ') from++;
            size_t k = strcspn(from, ".?!;");
            if (k >= sizeof(r->b)) k = sizeof(r->b) - 1;
            memcpy(r->b, from, k);
            r->b[k] = 0;
            char low[64];
            lower(low, sizeof(low), r->b);
            for (const char *const *w = WHEN; *w; w++) {
                const char *at = word(low, *w);
                if (at) { r->b[at - low] = 0; low[at - low] = 0; }
            }
            size_t bl = strlen(r->b);
            while (bl && (r->b[bl - 1] == ' ' || r->b[bl - 1] == ',')) r->b[--bl] = 0;
        }
    }
    return r->kind;
}
