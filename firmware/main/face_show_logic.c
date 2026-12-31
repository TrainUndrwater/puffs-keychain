#include "face_show_logic.h"
#include <string.h>

int face_show_check(const char *name, bool present, bool retired)
{
    size_t n = name ? strlen(name) : 0;
    if (!n || n >= sizeof(((face_show_t *)0)->shown) || strchr(name, '/') || strchr(name, '.') || strchr(name, ' '))
        return FACE_BAD_NAME;
    if (retired) return FACE_RETIRED;
    if (!present) return FACE_UNKNOWN;
    return FACE_OK;
}

void face_show_begin(face_show_t *f, const char *name, long long now_ms)
{
    f->on = true;
    strncpy(f->shown, name, sizeof(f->shown) - 1);
    f->shown[sizeof(f->shown) - 1] = 0;
    f->at_ms = now_ms;
}

static int over(face_show_t *f, const char *current)
{
    f->on = false;
    // another face came meanwhile (the owner picked one, or the shown one was hidden): it stays
    return current && !strcmp(current, f->shown) ? FACE_ACT_BACK : FACE_ACT_END;
}

int face_show_tick(face_show_t *f, const char *current, long long now_ms, long long idle_ms)
{
    if (!f->on) return FACE_ACT_NONE;
    long long since = now_ms - f->at_ms;
    if (!current || strcmp(current, f->shown)) return over(f, current);
    if (since >= FACE_SHOW_MS || idle_ms < since) return over(f, current);   // the time is up, or a touch since
    return FACE_ACT_NONE;
}

int face_show_back(face_show_t *f, const char *current)
{
    if (!f->on) return FACE_ACT_NONE;
    return over(f, current);
}

void face_title(const char *dir, char *out, size_t n)
{
    if (!out || !n) return;
    size_t i = 0;
    bool cap = true;
    for (; dir && dir[i] && i + 1 < n; i++) {
        char ch = dir[i] == '-' ? ' ' : dir[i];
        out[i] = cap && ch >= 'a' && ch <= 'z' ? (char)(ch - 'a' + 'A') : ch;
        cap = ch == ' ';
    }
    out[i] = 0;
}
