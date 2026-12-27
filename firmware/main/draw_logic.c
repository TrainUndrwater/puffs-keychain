// draw_logic.h: the drawing's decisions, no hardware (tests/host/test_drawing.py)
#include "draw_logic.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

// ---- asking for a picture: whole words or phrases, any case
static const char *const DRAW_WORDS[] = {
    "draw", "draws", "drawing", "drew", "sketch", "sketches", "sketching", "paint", "paints", "painting",
    "illustrate", "illustration", "doodle", "picture of", "image of", "pic of",
};

static bool any_word(const char *words, const char *const *list, size_t n)
{
    if (!words) return false;
    for (const char *p = words; *p; p++) {
        if (p > words && isalpha((unsigned char)p[-1])) continue;   // only where a word starts
        for (size_t i = 0; i < n; i++) {
            const char *w = list[i];
            size_t k = 0;
            while (w[k] && p[k] && tolower((unsigned char)p[k]) == w[k]) k++;
            if (!w[k] && !isalpha((unsigned char)p[k])) return true;   // "drawer" isn't "draw"
        }
    }
    return false;
}
bool draw_intent(const char *words) { return any_word(words, DRAW_WORDS, sizeof(DRAW_WORDS) / sizeof(DRAW_WORDS[0])); }

// asking for it to move (an animated drawing, a GIF): only plain words for motion asked of the picture itself
static const char *const ANIM_WORDS[] = {
    "animate", "animated", "animating", "animation", "gif", "gifs", "dancing", "dance", "dances", "moving picture",
    "waving", "wiggling", "spinning", "in motion", "that moves", "that move",
};
bool draw_anim_intent(const char *words) { return any_word(words, ANIM_WORDS, sizeof(ANIM_WORDS) / sizeof(ANIM_WORDS[0])); }

// ---- the request
static size_t utf8_cut(const char *s, size_t n)   // n bytes or fewer, never through a character
{
    size_t len = strlen(s);
    if (len <= n) return len;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
    return n;
}

bool draw_subject_clean(char *out, size_t n, const char *subject)
{
    if (!out || !n) return false;
    out[0] = 0;
    if (!subject) return false;
    while (*subject && (unsigned char)*subject <= 0x20) subject++;
    size_t k = 0;
    for (const char *p = subject; *p && k + 1 < n; p++) {
        unsigned char c = (unsigned char)*p;
        out[k++] = c < 0x20 || c == 0x7F ? ' ' : (char)c;
    }
    out[k] = 0;
    k = utf8_cut(out, DRAW_SUBJECT_MAX < n - 1 ? DRAW_SUBJECT_MAX : n - 1);
    out[k] = 0;
    while (k > 0 && out[k - 1] == ' ') out[--k] = 0;
    return k > 0;
}

int draw_body(char *out, size_t n, const char *subject)
{
    char s[DRAW_SUBJECT_MAX + 1];
    if (!out || !draw_subject_clean(s, sizeof(s), subject)) return -1;
    char esc[2 * DRAW_SUBJECT_MAX + 1];
    size_t k = 0;
    for (const char *p = s; *p; p++) {
        if (*p == '"' || *p == '\\') esc[k++] = '\\';
        esc[k++] = *p;
    }
    esc[k] = 0;
    int len = snprintf(out, n,
                       "{\"model\":\"" DRAW_MODEL "\",\"prompt\":\"" DRAW_PREFIX "%s\",\"n\":1,\"size\":\"" DRAW_SIZE "\","
                       "\"quality\":\"" DRAW_QUALITY "\",\"complexity\":\"low\",\"moderation\":\"auto\",\"output_format\":\"jpeg\","
                       "\"output_compression\":%d}",
                       esc, DRAW_COMPRESSION);
    return len > 0 && (size_t)len < n ? len : -1;
}

int draw_body_anim(char *out, size_t n, const char *subject)
{
    char s[DRAW_SUBJECT_MAX + 1];
    if (!out || !draw_subject_clean(s, sizeof(s), subject)) return -1;
    char esc[2 * DRAW_SUBJECT_MAX + 1];
    size_t k = 0;
    for (const char *p = s; *p; p++) {
        if (*p == '"' || *p == '\\') esc[k++] = '\\';
        esc[k++] = *p;
    }
    esc[k] = 0;
    int len = snprintf(out, n,
                       "{\"model\":\"" DRAW_MODEL "\",\"prompt\":\"" DRAW_PREFIX "%s. " DRAW_ANIM_TAIL "\",\"size\":\"" DRAW_ANIM_SIZE "\","
                       "\"quality\":\"" DRAW_QUALITY "\",\"output_format\":\"gif\",\"frame_count\":%d,\"frame_duration_ms\":%d}",
                       esc, DRAW_ANIM_FRAMES, DRAW_ANIM_FRAME_MS);
    return len > 0 && (size_t)len < n ? len : -1;
}

void draw_log_subject(char *out, size_t n, const char *subject)
{
    if (!out || !n) return;
    out[0] = 0;
    if (!subject) return;
    size_t chars = 0, k = 0, i = 0;
    for (; subject[i] && chars < DRAW_LOG_CHARS; chars++) {   // whole characters
        size_t step = 1;
        while (((unsigned char)subject[i + step] & 0xC0) == 0x80) step++;
        if (k + step + 4 > n) break;
        for (size_t j = 0; j < step; j++) {
            unsigned char c = (unsigned char)subject[i + j];
            out[k++] = c < 0x20 || c == 0x7F ? ' ' : (char)c;
        }
        i += step;
    }
    if (subject[i] && k + 4 <= n) { memcpy(out + k, "...", 3); k += 3; }
    out[k] = 0;
}

// ---- the answer
enum { SC_KEY, SC_COLON, SC_QUOTE, SC_DATA, SC_DONE };
static const char KEY[] = "\"b64_json\"";

void draw_scan_init(draw_scan_t *s, uint8_t *out, size_t cap, draw_sink_fn sink, void *ctx)
{
    memset(s, 0, sizeof(*s));
    s->out = out;
    s->cap = cap;
    s->sink = sink;
    s->ctx = ctx;
}

static void flush(draw_scan_t *s)
{
    if (s->k && !s->sink(s->ctx, s->out, s->k)) s->bad = s->wfail = true;
    s->k = 0;
}

static void put(draw_scan_t *s, uint8_t b)
{
    if (s->n < 4) s->head[s->n] = b;
    s->tail[0] = s->tail[1];
    s->tail[1] = b;
    s->n++;
    s->out[s->k++] = b;
    if (s->k >= s->cap) flush(s);
}

static int b64(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

void draw_scan_feed(draw_scan_t *s, const char *in, size_t n)
{
    for (size_t i = 0; i < n && !s->bad && s->st != SC_DONE; i++) {
        char c = in[i];
        switch (s->st) {
        case SC_KEY:
            if (c == KEY[s->km]) { if (!KEY[++s->km]) s->st = SC_COLON; }
            else s->km = c == KEY[0] ? 1 : 0;
            break;
        case SC_COLON:
            if (c == ':') s->st = SC_QUOTE;
            else if (c != ' ' && c != '\t' && c != '\r' && c != '\n') { s->st = SC_KEY; s->km = 0; }   // a key's name in a string
            break;
        case SC_QUOTE:
            if (c == '"') s->st = SC_DATA;
            else if (c != ' ' && c != '\t' && c != '\r' && c != '\n') s->bad = true;   // null, or not a string
            break;
        case SC_DATA: {
            if (s->esc) {   // JSON may write "\/"; "\n" and the like are only line breaks
                s->esc = false;
                if (c != '/') break;
            } else if (c == '\\') { s->esc = true; break; }
            else if (c == '"') { s->st = SC_DONE; break; }
            if (c == '=' || c == '\r' || c == '\n') break;
            int v = b64(c);
            if (v < 0) { s->bad = true; break; }
            s->acc = (s->acc << 6) | (uint32_t)v;
            s->bits += 6;
            if (s->bits >= 8) {
                s->bits -= 8;
                put(s, (uint8_t)(s->acc >> s->bits));
            }
            break;
        }
        }
    }
}

bool draw_scan_done(draw_scan_t *s)
{
    if (s->st == SC_DONE && !s->bad) flush(s);
    if (!(s->st == SC_DONE && !s->bad && s->n > 4)) return false;
    if (s->gif) return s->head[0] == 'G' && s->head[1] == 'I' && s->head[2] == 'F' && s->head[3] == '8' && s->tail[1] == 0x3B;
    return s->head[0] == 0xFF && s->head[1] == 0xD8 && s->tail[0] == 0xFF && s->tail[1] == 0xD9;
}

const char *draw_magic(const draw_scan_t *s)
{
    if (s->n < 2) return "none";
    if (s->head[0] == 0xFF && s->head[1] == 0xD8) return "JPEG";
    if (s->n >= 4 && s->head[0] == 'G' && s->head[1] == 'I' && s->head[2] == 'F' && s->head[3] == '8') return "GIF";
    if (s->n >= 4 && s->head[0] == 0x89 && s->head[1] == 'P' && s->head[2] == 'N' && s->head[3] == 'G') return "PNG";
    return "other";
}

bool draw_scan_complete(const draw_scan_t *s) { return s->st == SC_DONE; }

static const char FKEY[] = "\"output_format\"";
void draw_fmt_feed(draw_fmt_t *f, const char *in, size_t n)
{
    for (size_t i = 0; i < n && f->st != SC_DONE; i++) {
        char c = in[i];
        bool ws = c == ' ' || c == '\t' || c == '\r' || c == '\n';
        switch (f->st) {
        case SC_KEY:
            if (c == FKEY[f->km]) { if (!FKEY[++f->km]) f->st = SC_COLON; }
            else f->km = c == FKEY[0] ? 1 : 0;
            break;
        case SC_COLON:
            if (c == ':') f->st = SC_QUOTE;
            else if (!ws) { f->st = SC_KEY; f->km = 0; }
            break;
        case SC_QUOTE:
            if (c == '"') { f->st = SC_DATA; f->n = 0; }
            else if (!ws) { f->st = SC_KEY; f->km = 0; }
            break;
        case SC_DATA:
            if (c == '"') { f->v[f->n] = 0; f->st = SC_DONE; }
            else if (f->n < (int)sizeof(f->v) - 1) f->v[f->n++] = c;
            break;
        }
    }
}

const char *draw_scan_why(const draw_scan_t *s, bool cut)
{
    if (s->wfail) return ", couldn't write it";
    if (s->st == SC_DONE && !s->bad && s->gif && !strcmp(draw_magic(s), "JPEG")) return ", a JPEG, not the GIF asked for";
    if (s->st == SC_DONE && !s->bad && !s->gif && !strcmp(draw_magic(s), "GIF")) return ", a GIF, not a JPEG";
    if (s->st == SC_DONE && !s->bad && !strcmp(draw_magic(s), "PNG")) return ", a PNG, not a JPEG";
    if (s->bad || s->st == SC_DONE) return ", not a picture";
    return cut ? ", cut off" : ", no picture in the answer";
}

// ---- what an answer means
draw_outcome_t draw_outcome(int status, bool unsent, bool got_picture, int attempt, const char *err_body)
{
    // once more only when OpenAI surely made nothing: the request never went out whole, or a 5xx answered it. A drop
    // or a time-out after it was sent may still be a picture paid for, so never again by itself (21 Dec 7:51 PM)
    if (unsent || status >= 500) return attempt == 0 ? DRAW_RETRY : DRAW_FAIL;
    if (status == 0) return DRAW_FAIL;
    if (status == 200) return got_picture ? DRAW_OK : DRAW_FAIL;
    if (status == 401) return DRAW_NOKEY;
    if (status == 400 && err_body &&
        (strstr(err_body, "moderation_blocked") || strstr(err_body, "content_policy") || strstr(err_body, "safety")))
        return DRAW_REFUSED;
    return DRAW_FAIL;   // any other answer: never again by itself
}

const char *draw_fail_text(draw_outcome_t o)
{
    if (o == DRAW_REFUSED) return "OpenAI won't draw that one.";
    if (o == DRAW_NOKEY) return "No OpenAI key yet. Turn your Mac on once, then tap to try again.";
    return "Couldn't draw that, tap to try again";
}

// ---- the card
dcard_t draw_card_next(dcard_t s, dcev_t e, dact_t *act)
{
    dact_t a = DA_NONE;
    dcard_t n = s;
    switch (e) {
    case DE_START:   if (s == DC_NONE) { n = DC_LOADING; a = DA_DRAW; } break;
    case DE_PICTURE: if (s == DC_LOADING) n = DC_PICTURE; break;
    case DE_FAIL:    if (s == DC_LOADING) n = DC_FAILED; break;
    case DE_REFUSED: if (s == DC_LOADING) n = DC_REFUSED; break;
    case DE_TAP:
        if (s == DC_PICTURE) a = DA_OPEN;
        else if (s == DC_FAILED) { n = DC_LOADING; a = DA_DRAW; }   // tap to try again
        break;
    }
    if (act) *act = a;
    return n;
}

// ---- smaller
void draw_shrink_init(draw_shrink_t *s, int sw, int sh, int d, uint32_t *acc, uint16_t *out, int stride)
{
    *s = (draw_shrink_t){ .sw = sw, .sh = sh, .d = d, .sy = 0, .stride = stride, .y0 = 0, .rows = d, .acc = acc, .out = out };
    memset(acc, 0, (size_t)d * 4 * sizeof(uint32_t));
}

void draw_shrink_crop(draw_shrink_t *s, int rows)
{
    s->rows = rows < 1 ? 1 : rows > s->d ? s->d : rows;
    s->y0 = (s->d - s->rows) / 2;
}

void draw_shrink_rows_to(draw_shrink_t *s, draw_row_fn put, void *ctx)
{
    s->put = put;
    s->ctx = ctx;
}

void draw_shrink_row(draw_shrink_t *s, const uint8_t *rgb)
{
    if (s->sy >= s->sh) return;
    for (int x = 0; x < s->sw; x++, rgb += 3) {
        uint32_t *a = s->acc + (size_t)(x * s->d / s->sw) * 4;
        a[0] += rgb[0]; a[1] += rgb[1]; a[2] += rgb[2]; a[3]++;
    }
    int dy = s->sy * s->d / s->sh;
    s->sy++;
    if (s->sy < s->sh && s->sy * s->d / s->sh == dy) return;   // more rows for this one
    bool keep = dy >= s->y0 && dy < s->y0 + s->rows;   // outside the crop: added up and dropped
    uint16_t *o = s->put ? s->out : s->out + (size_t)(keep ? dy - s->y0 : 0) * s->stride;
    for (int x = 0; x < s->d; x++) {
        uint32_t *a = s->acc + (size_t)x * 4, c = a[3] ? a[3] : 1;
        if (!keep) { a[0] = a[1] = a[2] = a[3] = 0; continue; }
        uint32_t r = a[0] / c, g = a[1] / c, b = a[2] / c;
        o[x] = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
        a[0] = a[1] = a[2] = a[3] = 0;
    }
    if (keep && s->put) s->put(s->ctx, dy - s->y0, o);
}

bool draw_shrink_done(const draw_shrink_t *s) { return s->sy >= s->sh; }

// ---- the draw tool in a GPT call
bool draw_is_tool_call(const char *ev_type, const char *inner_type, const char *item_type, const char *name)
{
    return ev_type && inner_type && item_type && name && !strcmp(ev_type, "response.event") &&
           !strcmp(inner_type, "response.output_item.done") && !strcmp(item_type, "function_call") && !strcmp(name, "draw");
}

int draw_read_chunk(bool in_call, int full) { return in_call && full > DRAW_CALL_CHUNK ? DRAW_CALL_CHUNK : full; }
int draw_read_gap_ms(bool in_call) { return in_call ? DRAW_CALL_GAP_MS : 0; }

const char *draw_tool_reply(bool started)
{
    return started ? "Drawing it now. It shows in Messages in about a minute."
                   : "Nothing to draw, or the last picture is just landing. Ask again in a moment.";
}

bool draw_tool_output(char *out, size_t n, const char *call_id, bool started)
{
    size_t len = call_id ? strlen(call_id) : 0;
    if (!len || len > 64 || strspn(call_id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != len) return false;
    return draw_tool_output_text(out, n, call_id, draw_tool_reply(started));
}

bool draw_tool_output_text(char *out, size_t n, const char *call_id, const char *text)
{
    size_t len = call_id ? strlen(call_id) : 0;
    if (!text || !len || len > 64 || strspn(call_id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != len) return false;
    for (const char *p = text; *p; p++) if (*p == '"' || *p == '\\' || (unsigned char)*p < 0x20) return false;   // JSON as it is
    int k = snprintf(out, n, "{\"type\":\"response.item.create\",\"item\":{\"type\":\"function_call_output\",\"call_id\":\"%s\","
                             "\"output\":\"%s\"}}", call_id, text);
    return k > 0 && (size_t)k < n;
}

unsigned draw_pic_drop(const draw_pic_t *c, int n, int keep, size_t largest, size_t floor_b)
{
    if (n > 32) n = 32;
    int held = 0;
    for (int i = 0; i < n; i++) held += c[i].px;
    int over = held > keep ? held - keep : 0;   // all past keep
    if (largest < floor_b) over++;              // and under the floor, one more
    unsigned drop = 0;
    for (; over > 0; over--) {                  // the least recently seen off the glass first
        int old = -1;
        for (int i = 0; i < n; i++)
            if (c[i].px && !c[i].seen && !(drop >> i & 1u) && (old < 0 || c[i].at < c[old].at)) old = i;
        if (old < 0) break;                     // (the ones on the glass stay)
        drop |= 1u << old;
    }
    return drop;
}

bool draw_reveal_due(dcard_t was, dcard_t now, bool *revealed)
{
    bool due = now == DC_PICTURE && was == DC_LOADING && !*revealed;
    if (now == DC_PICTURE) *revealed = true;   // its one chance, taken or skipped
    return due;
}

bool draw_reveal_take(unsigned revealed, unsigned seq) { return seq && seq != revealed; }

bool draw_cut_retry(bool failed, int status, bool got, const char *why, int attempt)
{
    return failed && status == 200 && !got && attempt == 0 && why && strstr(why, "cut off");
}

const char *draw_fail_line(bool refused, bool nokey, const char *why)
{
    if (refused) return "The drawing didn't come: OpenAI wouldn't draw that";
    if (nokey) return "The drawing didn't come: your Mac hasn't shared the key yet";
    if (why && strstr(why, "cut off")) return "The drawing didn't come: Wi-Fi dropped while it came in";
    if (why && (strstr(why, "no room") || strstr(why, "too big"))) return "The drawing didn't come: not enough memory just then";
    return "The drawing didn't come through. Try asking again";
}

int draw_est_ms(const int *took, int n, bool anim)
{
    int v[DRAW_TOOK_KEEP], k = 0;
    for (int i = 0; i < n && k < DRAW_TOOK_KEEP; i++) if (took[i] > 0) v[k++] = took[i];
    if (!k) return anim ? DRAW_EST_ANIM_MS : DRAW_EST_STILL_MS;
    for (int i = 1; i < k; i++) for (int j = i; j > 0 && v[j - 1] > v[j]; j--) { int x = v[j]; v[j] = v[j - 1]; v[j - 1] = x; }
    return k & 1 ? v[k / 2] : (v[k / 2 - 1] + v[k / 2]) / 2;
}

int draw_ring_permille(int elapsed_ms, int est_ms)
{
    if (elapsed_ms <= 0) return 0;
    if (est_ms < 1000) est_ms = 1000;
    long long e = elapsed_ms, m = est_ms;
    if (e <= m) return (int)(900 * e * (2 * m - e) / (m * m));   // eases out: slowing as it nears 90% at the estimate
    return (int)(900 + 50 * (e - m) / e);                        // then creeps on, never reaching 95%
}

#define RING_SUBJECT_MAX 120  // about four lines of the bubble at 22 px
                              // Nav.c fits the label to its lines, at most four, "…" past that
void draw_ring_line(char *out, size_t n, const char *verb, const char *subject)
{
    if (!out || !n) return;
    char s[RING_SUBJECT_MAX + 4];
    const char *p = subject ? subject : "";
    while (*p == ' ') p++;
    if (!strncasecmp(p, "a ", 2)) p += 2; else if (!strncasecmp(p, "an ", 3)) p += 3; else if (!strncasecmp(p, "the ", 4)) p += 4;
    size_t len = strlen(p);
    if (len <= RING_SUBJECT_MAX) snprintf(s, sizeof(s), "%s", p);
    else {
        size_t k = RING_SUBJECT_MAX;
        while (k > 8 && p[k] != ' ') k--;   // on a word
        if (p[k] != ' ') k = utf8_cut(p, RING_SUBJECT_MAX);
        snprintf(s, sizeof(s), "%.*s…", (int)k, p);
    }
    snprintf(out, n, "%s %s", verb && *verb ? verb : "Drawing", s);
}

int draw_wait_lines(int text_h, int line_h, int most)
{
    int l = line_h > 0 ? (text_h + line_h - 1) / line_h : 1;
    return l < 1 ? 1 : l > most ? most : l;
}

bool draw_landed_note(char *out, size_t n, const char *subject, bool ok)
{
    char s[96];
    size_t k = 0;
    for (const char *p = subject ? subject : ""; *p && k + 1 < sizeof(s); p++)
        s[k++] = *p == '"' || *p == '\\' || (unsigned char)*p < 0x20 ? ' ' : *p;
    s[k] = 0;
    if (k == sizeof(s) - 1) k = utf8_cut(s, k), s[k] = 0;   // (on a whole character)
    // GPT-Live has no conversation.item.create: context goes in by an append (live-conversations guide: plain-string
    // content, delegation_id null for the whole session). thinking, not instructions: an instructions append can cut
    // off what Puffs is saying, and this needs no words now
    int w = snprintf(out, n, "{\"type\":\"session.thinking.append\",\"event_id\":\"draw_%s\",\"delegation_id\":null,"
                             "\"content\":\"The drawing (%s) %s\"}", ok ? "landed" : "failed", s,
                     ok ? "is finished and showing in Messages now. If they ask, it's done; don't call draw again for it."
                        : "could not be made; nothing more is being tried. If they ask, say so; they can ask again.");
    return w > 0 && (size_t)w < n;
}

// ---- a second ask while drawing
#define KIND_WORDS 24
static const char *const KIND_SKIP[] = { "the", "and", "with", "for", "that", "this", "its", "his", "her", "their", "some",
    "draw", "drawing", "picture", "image", "make", "please", "now", "into", "onto", "from", "has", "have", "also", "too" };
static int kind_words(const char *s, char w[][20], int most)
{
    int k = 0;
    while (s && *s && k < most) {
        while (*s && !isalnum((unsigned char)*s)) s++;
        char b[20];
        int j = 0;
        while (*s && isalnum((unsigned char)*s)) { if (j < 19) b[j++] = (char)tolower((unsigned char)*s); s++; }
        b[j] = 0;
        if (j < 3) continue;
        bool skip = false;
        for (size_t i = 0; i < sizeof(KIND_SKIP) / sizeof(KIND_SKIP[0]) && !skip; i++) skip = !strcmp(b, KIND_SKIP[i]);
        for (int i = 0; i < k && !skip; i++) skip = !strcmp(w[i], b);
        if (!skip) memcpy(w[k++], b, 20);
    }
    return k;
}
static bool has_word(char w[][20], int k, const char *x)
{
    for (int i = 0; i < k; i++) {
        if (!strcmp(w[i], x)) return true;
        size_t a = strlen(w[i]), b = strlen(x);   // a plural or a verb's -s: "dog" and "dogs"
        if ((a == b + 1 && w[i][b] == 's' && !strncmp(w[i], x, b)) || (b == a + 1 && x[a] == 's' && !strncmp(w[i], x, a))) return true;
    }
    return false;
}
draw_kind_t draw_kind(const char *cur, const char *next, char *added, size_t n)
{
    if (added && n) added[0] = 0;
    char c[KIND_WORDS][20], x[KIND_WORDS][20];
    int nc = kind_words(cur, c, KIND_WORDS), nx = kind_words(next, x, KIND_WORDS);
    int kept = 0;
    for (int i = 0; i < nc; i++) kept += has_word(x, nx, c[i]);
    int fresh = 0;
    for (int i = 0; i < nx; i++) {
        if (has_word(c, nc, x[i])) continue;
        if (added && n && fresh < 4) {
            size_t l = strlen(added);
            snprintf(added + l, n - l, "%s%s", l ? " " : "", x[i]);
        }
        fresh++;
    }
    if (!fresh) return DK_SAME;                               // nothing new: the same picture
    if (nc && kept * 10 >= nc * 6) return DK_CHANGE;          // most of the old one kept, something added
    if (added && n) added[0] = 0;
    return DK_NEW;
}

void draw_reply_text(char *out, size_t n, draw_reply_t r, const char *subject)
{
    char s[64];
    size_t k = 0;
    for (const char *p = subject ? subject : ""; *p && k + 1 < sizeof(s); p++)
        s[k++] = *p == '"' || *p == '\\' || (unsigned char)*p < 0x20 ? ' ' : *p;
    s[k] = 0;
    switch (r) {
    case DR_STARTED:
        snprintf(out, n, "Drawing %s now; it shows in Messages in about a minute, with a ring while it draws. Keep talking "
                         "meanwhile. If they change this picture, call draw again with the whole picture and the change. "
                         "Anything else, just answer.", s);
        break;
    case DR_CHANGED:
        snprintf(out, n, "Started it over with the change: %s. About a minute. Tell them in a few words.", s);
        break;
    case DR_QUEUED:
        snprintf(out, n, "One drawing is still coming; %s will be drawn right after it. Tell them in a few words.", s);
        break;
    case DR_SAME:
        snprintf(out, n, "That drawing is already on its way; it shows in Messages soon. Don't call draw again for it.");
        break;
    case DR_FULL:
        snprintf(out, n, "A drawing is coming and another is waiting; ask them to try that one once these land.");
        break;
    default:
        snprintf(out, n, "%s", draw_tool_reply(false));
        break;
    }
}
