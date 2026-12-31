#include "music_ask_logic.h"
#include <stdio.h>
#include <string.h>

bool ma_going(music_ask_t s) { return s >= MUSIC_ASK_WAITING && s <= MUSIC_ASK_RETRYING; }
ma_view_t ma_view(music_ask_t s, bool latest, bool talking)
{
    if (!latest || s == MUSIC_ASK_NONE) return MA_OLD;
    switch (s) {
    case MUSIC_ASK_WAITING:
    case MUSIC_ASK_SEARCHING: return talking ? MA_TALK : MA_FIND;   // (in a talk a search only looks at Recent first)
    case MUSIC_ASK_LISTENING:
    case MUSIC_ASK_RETRYING: return MA_FIND;
    case MUSIC_ASK_PLAYING:
    case MUSIC_ASK_SILENT: return MA_PLAY;
    case MUSIC_ASK_NOT_STARTED: return MA_NOT;
    case MUSIC_ASK_CANT_TELL: return MA_CANT;
    default: return MA_STOPPED;
    }
}

void ma_face(ma_view_t v, bool silent, const char *asked, const char *song, const char *room, int more, const char *why, ma_face_t *o)
{
    static const struct { const char *main; ma_glyph_t g; ma_tap_t tap; } F[] = {
        [MA_OLD] = { "Go to music", MA_G_PLAY, MA_T_MUSIC }, [MA_TALK] = { "Go to music", MA_G_PLAY, MA_T_WAIT },
        [MA_FIND] = { "Finding it\xE2\x80\xA6", MA_G_RING, MA_T_WAIT }, [MA_PLAY] = { "Playing", MA_G_BARS, MA_T_MUSIC },
        [MA_NOT] = { "It didn't start", MA_G_RETRY, MA_T_AGAIN }, [MA_CANT] = { "Can't tell if it plays", MA_G_PLAY, MA_T_MUSIC },
        [MA_STOPPED] = { "", MA_G_PLAY, MA_T_MUSIC } };
    memset(o, 0, sizeof(*o));
    o->glyph = F[v].g;
    o->tap = F[v].tap;
    o->grey = v == MA_STOPPED;
    o->wide = v == MA_CANT;
    snprintf(o->main, sizeof(o->main), "%s", v == MA_STOPPED ? asked : v == MA_PLAY && *song ? song : F[v].main);
    if (v == MA_STOPPED) snprintf(o->sub, sizeof(o->sub), "Stopped");
    else if (v == MA_NOT) snprintf(o->sub, sizeof(o->sub), "%s", *why ? why : "Tap to try again");
    else if (v != MA_PLAY) snprintf(o->sub, sizeof(o->sub), "%s", v == MA_FIND && *why ? why : asked);
    else if (silent) snprintf(o->sub, sizeof(o->sub), "Volume is at 0");
    else if (*why) snprintf(o->sub, sizeof(o->sub), "%s", why);
    else if (!*room) snprintf(o->sub, sizeof(o->sub), "%s", *song ? "Playing" : asked);
    else if (more > 0) snprintf(o->sub, sizeof(o->sub), "In %s + %d", room, more);
    else snprintf(o->sub, sizeof(o->sub), "In %s", room);
}

const char *ma_why(const char *said, const char *shown)
{
    if (strstr(said, "which rooms they mean") || strstr(said, "which they mean")) return "Which room?";   // sr_pick's question
    static const char *const PLAIN[] = { "The TV is on there", "Sonos couldn't find it", "Sign in to Sonos first", "Sonos sign-in ended" };
    for (size_t i = 0; i < sizeof(PLAIN) / sizeof(PLAIN[0]); i++) if (!strcmp(shown, PLAIN[i])) return PLAIN[i];
    return "";
}

const char *ma_short(const char *shown)
{
    static const char *const SAY[][2] = {
        { "The TV is on there", "TV is on" }, { "Speakers didn't answer", "No answer\nNo reply" }, { "Sonos didn't answer", "No answer\nNo reply" },
        { "Sonos couldn't find it", "Not found\nNo song" }, { "Sign in to Sonos first", "Sign in" }, { "Sonos sign-in ended", "Sign in" },
        { "Puffs is low on memory", "Try later" } };
    for (size_t i = 0; i < sizeof(SAY) / sizeof(SAY[0]); i++) if (!strcmp(shown, SAY[i][0])) return SAY[i][1];
    return "Didn't start\nFailed";
}

bool ma_end_talk(const ma_end_t *e)
{
    const int quiet = e->asked ? MA_END_ASKED_MS : MA_END_QUIET_MS;
    if (!e->waits || e->busy || e->speaking || e->you_quiet_ms < quiet) return false;
    if (e->unanswered && (e->you_quiet_ms < MA_END_LATE_MS || e->puffs_quiet_ms < MA_END_LATE_MS)) return false;                  // they went on: Puffs answers that first
    return e->puffs_since ? e->puffs_quiet_ms >= quiet : e->since_ms >= MA_END_MOST_MS;
}

void ma_zero(char *out, size_t n, int zero, int of, const char *names)
{
    out[0] = 0;
    if (zero <= 0 || of <= 0) return;
    if (zero >= of) snprintf(out, n, "Volume is at 0");
    else if (*names && strlen(names) <= MA_ZERO_NAMES) snprintf(out, n, "%s at 0", names);
    else snprintf(out, n, "%d of %d rooms at 0", zero, of);
}
