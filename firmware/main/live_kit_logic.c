#include "live_kit_logic.h"
#include <stdio.h>
#include <string.h>

kit_act_t kit_reply(int status, bool reached, bool good)
{
    if (!reached) return KIT_KEEP;     // the Mac is off or away: what Puffs has is what it uses
    if (status == 200) return good ? KIT_STORE : KIT_KEEP;
    if (status == 410) return KIT_ERASE;
    return KIT_KEEP;                   // 204: current; anything else says nothing about the key
}

bool kit_fields_ok(const char *v, const char *key, const char *session)
{
    if (!v || !key || !session) return false;
    size_t nv = strlen(v), nk = strlen(key), ns = strlen(session);
    if (!nv || nv > KIT_V_MAX || nk < 8 || nk > KIT_KEY_MAX || ns < 2 || ns > KIT_SESSION_MAX) return false;
    for (const char *p = v; *p; p++)
        if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z'))) return false;
    for (const char *p = key; *p; p++)  // it goes in a header line
        if (*p <= ' ' || *p > '~' || *p == '"' || *p == '\\') return false;
    return session[0] == '{' && session[ns - 1] == '}';
}

int kit_most_ms(int most_seconds)
{
    if (most_seconds <= 0) most_seconds = KIT_MOST_S;
    if (most_seconds < 60) most_seconds = 60;
    if (most_seconds > 3600) most_seconds = 3600;
    return most_seconds * 1000;
}

int live_mac_wait_ms(bool have_kit) { return have_kit ? LIVE_MAC_WAIT_MS : LIVE_CONNECT_MS; }
bool live_try_mac(bool mac_known_off, bool have_kit) { return !(mac_known_off && have_kit); }
bool live_go_solo(mac_reach_t mac, bool have_kit, bool away) { return mac == MAC_UNREACHED && have_kit && !away; }

live_end_t live_solo_check(int64_t now, int64_t began, int64_t heard, bool talking, int most_ms)
{
    if (now - began > most_ms) return LIVE_TOO_LONG;
    if (!talking) return now - began > LIVE_CONNECT_MS ? LIVE_NO_ANSWER : LIVE_GO;
    return now - heard > LIVE_SOLO_QUIET_MS ? LIVE_QUIET : LIVE_GO;
}

live_ev_t live_solo_event(const char *type)
{
    if (!type) return EV_OTHER;
    if (!strcmp(type, "session.input_transcript.delta")) return EV_YOU;
    if (!strcmp(type, "session.output_transcript.delta")) return EV_PUFFS;
    if (!strcmp(type, "session.started")) return EV_STARTED;
    if (!strcmp(type, "session.closed")) return EV_CLOSED;
    if (!strcmp(type, "error")) return EV_ERROR;
    if (!strcmp(type, "session.delegation.created")) return EV_DELEGATED;
    return EV_OTHER;
}

static bool word_char(char c, bool space)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-' || (space && c == ' ');
}

bool live_sid_ok(const char *sid)
{
    size_t n = sid ? strlen(sid) : 0;
    if (!n || n > 200) return false;
    for (const char *p = sid; *p; p++) if (!word_char(*p, false)) return false;
    return true;
}

bool live_carry_on(bool answered, bool stopping, bool down) { return answered && !stopping && !down; }

bool mac_gone(int failures, int64_t failing_ms, bool in_call) { return !in_call && failures >= 3 && failing_ms >= MAC_GONE_MS; }
