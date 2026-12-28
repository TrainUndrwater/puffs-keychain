// talk_home_logic.c: see talk_home_logic.h.
#include "talk_home_logic.h"
#include <string.h>

static bool is_space(char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r'; }

bool tw_has_words(const char *t)
{
    for (; t && *t; t++) {
        unsigned char c = (unsigned char)*t;
        if (c >= 0x80 || (c >= '0' && c <= '9') || ((c | 0x20) >= 'a' && (c | 0x20) <= 'z')) return true;
    }
    return false;
}

tw_step_t tw_on_partial(bool listening, bool chat_open, bool open_on_words, const char *text)
{
    if (!listening || !tw_has_words(text)) return TW_IGNORE;
    if (chat_open) return TW_FILL;
    return open_on_words ? TW_OPEN_FILL : TW_IGNORE;
}

bool tw_event_opens(tw_event_t ev, const char *text)
{
    switch (ev) {
    case TW_EV_YOU:   return tw_has_words(text);
    case TW_EV_PUFFS: return text && *text;
    case TW_EV_EXTRA:
    case TW_EV_AGAIN: return true;
    case TW_EV_SOLO:  return false;
    }
    return false;
}

bool tw_home_left(bool on_home, bool chat_open, bool alerts_up, bool screen_dark)
{
    if (chat_open) return false;   // Messages opened: its own rules from here on
    return !on_home || alerts_up || screen_dark;
}

size_t tw_common(const char *shown, const char *target)
{
    if (!shown || !target) return 0;
    size_t n = strlen(shown);
    if (!strncmp(shown, target, n)) return n;   // more of the same: all of it stays
    size_t p = 0;
    while (shown[p] && shown[p] == target[p]) p++;
    while (p > 0 && !is_space(target[p - 1])) p--;   // back to the last whole word both agree on
    while (p > 0 && is_space(target[p - 1])) p--;
    return p;
}

int tw_count_words(const char *t, size_t from)
{
    int n = 0;
    if (!t) return 0;
    for (const char *c = t + from; *c; c++) if (!is_space(*c) && (is_space(c[1]) || !c[1])) n++;
    return n;
}

size_t tw_words_end(const char *t, size_t from, int n)
{
    size_t i = from, len = strlen(t);
    for (int k = 0; k < n && i < len; k++) {
        while (i < len && is_space(t[i])) i++;
        while (i < len && !is_space(t[i])) i++;
    }
    return i;
}

int tw_group_words(int pending, long long since_ms, long long behind_ms)
{
    if (pending <= 0 || since_ms < TW_GROUP_MS) return 0;
    if (behind_ms >= TW_BEHIND_MS - TW_GROUP_MS) return pending;   // never more than TW_BEHIND_MS behind
    int groups = TW_BEHIND_MS / TW_GROUP_MS;    // what's left shows within this many groups
    int n = (pending + groups - 1) / groups;    // 1-3 words a group up to 9 waiting; more only to keep up
    return n < 1 ? 1 : n;
}

bool tw_tick_ok(long long now_us, long long last_us, int gap_ms, bool night, bool haptics_off, bool finger, bool busy)
{
    if (now_us - last_us < (long long)gap_ms * 1000) return false;   // let go, never queued
    return !finger && !haptics_off && !busy && !night;
}
