// notes_add_logic.h: no hardware (tests/host/test_notes_add.py)
#include "notes_add_logic.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define LETTER(c) (isalnum((unsigned char)(c)) || ((unsigned char)(c) & 0x80) || (c) == '\'')

static bool in(const char *const *l, const char *w) { for (; *l; l++) if (!strcmp(*l, w)) return true; return false; }
// the word at or after s (small letters) into w; where it begins, *end after it. NULL: no more
static const char *word(const char *s, char w[24], const char **end)
{
    while (*s && !LETTER(*s)) s++;
    if (!*s) return NULL;
    const char *b = s;
    size_t k = 0;
    for (; LETTER(*s); s++) if (k < 23) w[k++] = (char)tolower((unsigned char)*s);
    w[k] = 0;
    *end = s;
    return b;
}
static bool starts(const char *s, const char *p)   // whole words
{
    size_t n = strlen(p);
    return !strncasecmp(s, p, n) && !LETTER(s[n]);
}
static const char *past(const char *s, const char *const *l)   // each of these at the front, as often as they come
{
    for (bool more = true; more;) {
        more = false;
        while (*s && !LETTER(*s)) s++;
        for (const char *const *w = l; *w && !more; w++) if (starts(s, *w)) { s += strlen(*w); more = true; }
    }
    return s;
}
static bool has(const char *s, const char *const *l)
{
    char w[24];
    const char *e;
    for (const char *p = s; (p = word(p, w, &e)); p = e) if (in(l, w)) return true;
    return false;
}
static void copy(char *out, size_t n, const char *s, const char *e)   // trimmed; cut on a letter
{
    while (s < e && isspace((unsigned char)*s)) s++;
    while (e > s && isspace((unsigned char)e[-1])) e--;
    size_t k = (size_t)(e - s);
    if (k >= n) { k = n - 1; while (k && ((unsigned char)s[k] & 0xC0) == 0x80) k--; }
    memmove(out, s, k);
    out[k] = 0;
}

static const char *const LIST[] = { "list", "lists", NULL };
static const char *const EITHER[] = { "list", "lists", "note", "notes", NULL };
static const char *const DET[] = { "my", "the", "our", "their", "his", "her", "your", "that", "this", "a", "an", "another", NULL };
static const char *const CALLED[] = { "about", "called", "named", "titled", "for", "on", "of", "regarding", NULL };

// ---- their words
static void tidy(char *text, bool list)   // what's left of "some milk please"; commas part a list's things
{
    static const char *const TAIL[] = { "please", "too", "as well", "for me", "thanks", "thank you", NULL };
    static const char *const VAGUE[] = { "it", "this", "that", "those", "these", "them", "something", "stuff", "some things", "some stuff", "a few things", "things",
        "an item", "items", "some items", "one thing", "a thing", "something else", "one more thing", "down", NULL };
    size_t n = strlen(text);
    for (bool more = true; more;) {
        more = false;
        while (n && strchr(" ,.;:-!?", text[n - 1])) text[--n] = 0;
        for (const char *const *w = TAIL; *w && !more; w++) {
            size_t k = strlen(*w);
            if (n >= k && !strcasecmp(text + n - k, *w) && (n == k || !LETTER(text[n - k - 1]))) { text[n -= k] = 0; more = true; }
        }
    }
    size_t at = strspn(text, " ,.;:-");
    memmove(text, text + at, (n -= at) + 1);
    for (const char *const *w = VAGUE; *w; w++) if (!strcasecmp(text, *w)) { text[0] = 0; return; }
    if (!list) return;
    char *last = NULL;
    for (char *p = text; (p = strstr(p, ", ")); p++) { p[0] = '\n'; last = p; }
    if (!last) return;                        // "salt and pepper": one thing, as they said it
    char *p = last + 2;
    if (!strncasecmp(p, "and ", 4)) memset(p, ' ', 3);
    else if ((p = strcasestr(p, " and "))) { memset(p, ' ', 4); *p = '\n'; }
}

// "to my shopping list" in s: where it begins, the name and what comes after. NULL: none
typedef struct { const char *from, *mid, *mid_e, *after; bool list, det, one; } place_t;
static bool place(const char *s, place_t *o)
{
    static const char *const TO[] = { "to", "on", "onto", "in", "into", "under", NULL };
    bool got = false;
    char w[24];
    const char *e;
    for (const char *p = s; (p = word(p, w, &e)); p = e) {
        if (!in(TO, w)) continue;
        place_t c = { .from = p, .mid = e };
        const char *q = e, *qe;
        char v[24], was[24] = "";
        for (int i = 0; i < 9; i++) {
            const char *b = word(q, v, &qe);
            if (!b || memchr(q, '.', (size_t)(b - q)) || memchr(q, ':', (size_t)(b - q)) || memchr(q, '?', (size_t)(b - q)) || memchr(q, '!', (size_t)(b - q))) break;
            if (!i && in(DET, v)) { c.det = true; c.one = !strcmp(v, "a") || !strcmp(v, "another"); c.mid = qe; }
            else if (in(EITHER, v)) {
                if (!strcmp(was, "voice")) break;
                c.list = in(LIST, v);
                c.mid_e = b;
                c.after = qe;
                break;
            }
            strcpy(was, v);
            q = qe;
        }
        if (!c.after || (got && o->det && !c.det) || (got && !c.det)) continue;
        *o = c;                               // the last "to my...", so that "a call to the bank" stays what is added
        got = true;
        if (p == s) break;                    // "add to my list ...": the rest is what is added
    }
    return got;
}

char na_route(const char *words, na_ask_t *a)
{
    static const char *const FIRST[] = { "hey", "ok", "okay", "oh", "so", "um", "puffs", "please", "can you", "could you", "would you", "will you", "can we", "can i",
        "and", "also", "then", "just", "go ahead and", "i want you to", "i need you to", "i'd like you to", "i want to", "i'd like to", "i need to", "let's", NULL };
    static const char *const ADD[] = { "add", "put", "append", "write", "jot", "stick", NULL };
    static const char *const CHANGE[] = { "remove", "delete", "erase", "cross", "clear", "change", "rename", "edit", "move", "replace", "rewrite", "update", "fix", NULL };
    static const char *const OFF[] = { "take", "check", "tick", "scratch", NULL };
    static const char *const AWAY[] = { "off", NULL };
    a->to[0] = a->text[0] = 0;
    size_t k = 0;
    for (const char *s = words ? words : ""; *s && k + 1 < sizeof(a->t);) {
        if (!strncmp(s, "\xE2\x80\x99", 3)) { a->t[k++] = '\''; s += 3; }
        else { a->t[k++] = (unsigned char)*s < ' ' ? ' ' : *s; s++; }
    }
    a->t[k] = 0;
    for (const char *s = a->t; s; s = (s = strpbrk(s, ".!?,;")) ? s + 1 : NULL) {
        char w[24];
        const char *e, *b = word(past(s, FIRST), w, &e);
        if (!b) break;
        if ((in(CHANGE, w) || (in(OFF, w) && has(e, AWAY))) && has(e, EITHER) && !strcasestr(e, "voice note") && !strcasestr(e, "mail")) return 'x';
        if (!in(ADD, w)) continue;
        while (isspace((unsigned char)*e)) e++;
        if (starts(e, "down")) { e += 4; while (isspace((unsigned char)*e)) e++; }
        place_t p = { 0 };
        if (!place(e, &p)) {
            if (strcmp(w, "add") || has(e, EITHER)) continue;
            copy(a->text, sizeof(a->text), e, e + strlen(e));
            tidy(a->text, true);
            return 'a';                       // to what, they didn't say
        }
        const char *end = p.after + strlen(p.after), *more = p.after, *name = NULL, *name_e = NULL;
        char v[24], mid[RM_TO_MAX + 1];
        const char *ve, *c = word(p.after, v, &ve);
        copy(mid, sizeof(mid), p.mid, p.mid_e);
        copy(a->text, sizeof(a->text), e, p.from);
        const bool bare = !mid[0] || !strcasecmp(mid, "new");
        if (c && bare && in(CALLED, v) && strspn(p.after, " ") == (size_t)(c - p.after) && (!p.list || (strcmp(v, "on") && strcmp(v, "regarding")))) {   // "my note about X"
            name = ve;
            name_e = name + strcspn(name, ".!?,;:");
            const char *that = a->text[0] ? NULL : strcasestr(name, " that ");
            if (that && that < name_e) name_e = that;
            more = name_e;
        }
        if (!a->text[0]) {
            while (*more && strchr(" ,.;:-", *more)) more++;
            if (starts(more, "that") || starts(more, "saying")) more += *more == 't' || *more == 'T' ? 4 : 6;
            copy(a->text, sizeof(a->text), more, end);
        }
        tidy(a->text, p.list);
        const char *one = p.one && !strncasecmp(mid, "new", 3) ? "a " : "", *what = p.list ? "list" : "note";
        if (name) {
            char x[RM_TO_MAX + 1];
            copy(x, sizeof(x), name, name_e);
            tidy(x, false);
            snprintf(a->to, sizeof(a->to), "%s%s%s about %.*s", one, mid[0] ? "new " : "", what, RM_TO_MAX - 20, x);
        } else snprintf(a->to, sizeof(a->to), "%s%.*s%s%s", one, RM_TO_MAX - 8, mid, mid[0] ? " " : "", what);
        return 'a';
    }
    return 0;
}

// ---- which one
static const char *const LITTLE[] = { "the", "a", "an", "my", "our", "their", "his", "her", "your", "this", "that", "and", "of", "for", "about", "on", "in", "to", "one",
    "please", "list", "lists", "note", "notes", NULL };
static size_t squash(char *out, size_t n, const char *s, int sn)   // its letters and digits only
{
    size_t k = 0;
    for (int i = 0; i < sn && k + 1 < n; i++) if (isalnum((unsigned char)s[i]) || ((unsigned char)s[i] & 0x80)) out[k++] = (char)tolower((unsigned char)s[i]);
    out[k] = 0;
    return k;
}
static void stem(char *w)                     // "groceries" and "grocery", "kid's" and "kids"
{
    char *p = strchr(w, '\'');
    if (p) *p = 0;
    size_t k = strlen(w);
    if (k > 4 && !strcmp(w + k - 3, "ies")) strcpy(w + k - 3, "y");
    else if (k > 3 && w[k - 1] == 's') w[k - 1] = 0;
}
static bool inside(const char *a, const char *b, int *of)   // every telling word of a is one of b's
{
    char w[24], v[24];
    const char *e, *ve;
    bool all = true;
    *of = 0;
    for (const char *p = a; (p = word(p, w, &e)); p = e) {
        if (in(LITTLE, w)) continue;
        stem(w);
        (*of)++;
        bool got = false;
        for (const char *q = b; !got && (q = word(q, v, &ve)); q = ve) { stem(v); got = !strcmp(w, v); }
        all = all && got;
    }
    return all && *of;
}

bool na_inside(const char *a, const char *b) { int of; return inside(a, b, &of); }
size_t na_squash(char *out, size_t n, const char *s, int sn) { return squash(out, n, s, sn); }

static bool is_list(const char *p) { return !strncasecmp(p, "Lists/", 6) && !strchr(p + 6, '/'); }
static void bare_path(char *out, size_t n, const char *p, int pn)   // without its ".md"
{
    if (pn > 3 && !strncasecmp(p + pn - 3, ".md", 3)) pn -= 3;
    snprintf(out, n, "%.*s", pn, p);
}

void na_find(na_find_t *f, const char *to)
{
    memset(f, 0, sizeof(*f));
    char t[RM_TO_MAX + 1], w[24];
    const char *e, *s = t;
    copy(t, sizeof(t), to, to + strlen(to));
    bare_path(f->name[0], sizeof(f->name[0]), t, (int)strlen(t));
    strcpy(t, f->name[0]);
    if (is_list(t)) { f->kind = 'L'; s = t + 6; }
    else if (strchr(t, '/')) f->kind = 'N';
    else {
        char v[24];
        const char *ve;
        while (word(s, w, &e) && in(DET, w) && word(e, v, &ve)) {   // "my", "the"
            f->a_new = !strcmp(w, "a") || !strcmp(w, "another");
            s = e;
        }
        if (word(s, w, &e) && !strcmp(w, "new") && word(e, v, &ve) && in(EITHER, v)) { f->fresh = true; s = e; }   // "a new list for camp"
        if (word(s, w, &e) && in(EITHER, w)) {
            f->kind = in(LIST, w) ? 'L' : 'N';
            s = e;
            if (word(s, w, &e) && in(CALLED, w)) s = e;
            if (word(s, w, &e) && in(DET, w) && word(e, v, &ve)) s = e;
        } else {
            const char *last = NULL, *pe;
            for (const char *q = s, *b; (b = word(q, w, &pe)); q = pe) last = b;
            if (last && in(EITHER, w)) { f->kind = in(LIST, w) ? 'L' : 'N'; t[last - t] = 0; }   // (w: the last one)
        }
    }
    while (isspace((unsigned char)*s)) s++;
    copy(f->name[0], sizeof(f->name[0]), s, s + strlen(s));
    if (f->fresh) strcpy(f->name[1], f->name[0]);
    else if (word(f->name[0], w, &e) && !strcmp(w, "new") && *e) {
        f->fresh = true;
        copy(f->name[1], sizeof(f->name[1]), e, e + strlen(e));
    } else f->a_new = false;
}

static int alike(const char *name, const char *path, const char *title, bool list)   // 4: that very name. 3: the same words. 2: in its name. 1: its name is in it
{
    char a[RM_TO_MAX + 8], b[2 * RM_TO_MAX];
    int of;
    if (!*name) return 0;
    if (strchr(name, '/') && !strcasecmp(name, path)) return 4;
    size_t an = squash(a, sizeof(a) - 4, name, (int)strlen(name)), bn = squash(b, sizeof(b), title, (int)strlen(title));
    if (an && !strcmp(a, b)) return 4;
    if (list && an && bn == an + 4 && !strncmp(a, b, an) && !strcmp(b + an, "list")) return 3;
    const bool mine = inside(name, title, &of), its = inside(title, name, &of);
    return mine && its ? 3 : mine ? 2 : its ? 1 : 0;
}

void na_see(na_find_t *f, const char *path, int n)
{
    char p[2 * RM_TO_MAX];
    if (n == 9 && !strncmp(path, RM_NOTE, 9)) return;   // what they asked to be remembered has its own way (RM_TOOL_JSON)
    const bool longer = n > RM_TO_MAX;
    bare_path(p, sizeof(p), path, n);
    const bool list = is_list(p);
    if ((f->kind == 'L' && !list) || (f->kind == 'N' && list)) return;
    const char *slash = strrchr(p, '/'), *title = slash ? slash + 1 : p;
    for (int i = 0; i < 1 + f->fresh; i++) {
        na_like_t *l = &f->like[i];
        const int how = alike(f->name[i], p, title, list);
        if (!how || how < l->best) continue;
        if (how > l->best) *l = (na_like_t){ .best = how };
        bool had = false;
        for (int j = 0; j < l->n && j < NA_LIKE; j++) had = had || !strcasecmp(l->path[j], p);
        if (had) continue;
        if (l->n < NA_LIKE) copy(l->path[l->n], sizeof(l->path[0]), p, p + strlen(p));
        l->longer = l->longer || longer;
        l->n++;
    }
}

static void mac_name(char out[RM_TO_MAX + 1], const char *name)   // puffs_tools.py _list_path: letters, digits and spaces, as a title
{
    size_t k = 0;
    bool in_word = false;
    while (*name == ' ') name++;
    for (; *name && k < RM_TO_MAX; name++) {
        const unsigned char c = (unsigned char)*name;
        if (c & 0x80 || (!isalnum(c) && c != ' ') || (c == ' ' && !k)) continue;
        out[k++] = (char)(in_word ? tolower(c) : toupper(c));
        in_word = isalpha(c);
    }
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
}

static const na_like_t *best_of(const na_find_t *f)
{
    if (f->fresh && f->like[0].best < 3 && f->like[1].best >= f->like[0].best) return &f->like[1];
    return &f->like[0];
}

na_which_t na_which(const na_find_t *f, bool answer, char *op, char to[RM_TO_MAX + 1], bool *box)
{
    const na_like_t *l = best_of(f);
    *box = false;
    if (!f->name[0][0]) return NA_NAME;
    if (l->best >= 3 || (l->n && !(f->fresh && f->kind != 'N'))) {
        if (l->n > 1) return NA_SEVERAL;
        const bool list = is_list(l->path[0]);
        if (l->best == 1 || (l->best == 2 && list && !answer)) return NA_SEVERAL;   // only like it: asked about, not guessed
        if (l->longer) return NA_LONG;
        char name[RM_TO_MAX + 1];
        *op = list ? 'L' : 'N';
        if (list) {
            mac_name(name, l->path[0] + 6);
            if (!strcasecmp(name, l->path[0] + 6)) { strcpy(to, name); return NA_ONE; }
            *op = 'N';
            *box = true;
        }
        if (strlen(l->path[0]) + 3 > RM_TO_MAX) return NA_LONG;
        snprintf(to, RM_TO_MAX + 1, "%.*s.md", RM_TO_MAX - 3, l->path[0]);
        return NA_ONE;
    }
    if (f->kind != 'L' && !(f->fresh && l->n && !f->kind)) return NA_NONE;
    *op = 'L';
    mac_name(to, f->fresh && (f->a_new || f->like[1].n) ? f->name[1] : f->name[0]);
    return to[0] ? NA_NEW : NA_NAME;
}

void na_names(const na_find_t *f, char *out, size_t n)
{
    const na_like_t *l = best_of(f);
    size_t k = 0;
    if (n) out[0] = 0;
    for (int i = 0; i < l->n && i < NA_LIKE; i++) {
        int w = snprintf(out + k, n - k, "%s%s", i ? "; " : "", is_list(l->path[i]) ? l->path[i] + 6 : l->path[i]);
        if (w < 0 || (size_t)w >= n - k) { out[k] = 0; break; }
        k += (size_t)w;
    }
    if (l->n > NA_LIKE && k + 16 < n) snprintf(out + k, n - k, "; and %d more", l->n - NA_LIKE);
}

void na_title(char *out, size_t n, char op, const char *to)
{
    const char *slash = op == 'N' ? strrchr(to, '/') : NULL, *t = slash ? slash + 1 : to;
    int tn = (int)strlen(t);
    snprintf(out, n, "%.*s", op == 'N' && tn > 3 ? tn - 3 : tn, t);
}
