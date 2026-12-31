// music_ask_logic.h: the thin Sonos card in Messages (29 Dec). Music asked for
// by voice starts by itself once the talk is over; the card only says how it goes, and a tap goes to see it. Pure
#pragma once
#include <stdbool.h>
#include <stddef.h>

// how the latest request goes (music.c; music.h says who sets it)
typedef enum {
    MUSIC_ASK_NONE,        // nothing asked for since the start
    MUSIC_ASK_WAITING,     // for the call's end
    MUSIC_ASK_SEARCHING, MUSIC_ASK_LISTENING, MUSIC_ASK_RETRYING,
    MUSIC_ASK_PLAYING,     // the leader plays, and something new since the order; or a Recent entry was started
    MUSIC_ASK_SILENT,      // so, with every room at 0 or muted (as it was when it started)
    MUSIC_ASK_NOT_STARTED, MUSIC_ASK_CANT_TELL, MUSIC_ASK_CANCELLED,
} music_ask_t;

typedef enum { MA_OLD, MA_TALK, MA_FIND, MA_PLAY, MA_NOT, MA_CANT, MA_STOPPED } ma_view_t;   // OLD: a newer request, or before a restart
typedef enum { MA_G_PLAY, MA_G_RING, MA_G_BARS, MA_G_RETRY } ma_glyph_t;
typedef enum { MA_T_MUSIC, MA_T_WAIT, MA_T_AGAIN } ma_tap_t;     // Music; Now playing, waiting for it; one more try. Never a cancel
typedef struct { char main[96], sub[128]; ma_glyph_t glyph; ma_tap_t tap; bool grey, wide; } ma_face_t;   // wide: no wordmark, the words need its place

ma_view_t ma_view(music_ask_t s, bool latest, bool talking);
bool ma_going(music_ask_t s);     // not over yet
// asked: the request; song, room, more: what plays, where, and how many rooms beside it; why: a plain reason it didn't start, what it waits for, or which rooms are at 0; or ""
void ma_face(ma_view_t v, bool silent, const char *asked, const char *song, const char *room, int more, const char *why, ma_face_t *out);
#define MA_ZERO_NAMES 18                                   // the names of the rooms at 0, if they are this short; else how many
void ma_zero(char *out, size_t n, int zero, int of, const char *names);
const char *ma_why(const char *said, const char *shown);   // the reason worth its place on the card, or ""
const char *ma_short(const char *shown);                    // the toast's reason, short enough for the bar at the top of home

// The talk ends by itself once the music has been asked for and Puffs has said so, if they say no more (~3 s)
#define MA_END_QUIET_MS 3000
#define MA_END_ASKED_MS 6000      // "Include the Den too?" was asked: time to answer
#define MA_END_LATE_MS  8000      // their words with no answer: a late copy of what they said before, not more
#define MA_END_MOST_MS  9000      // Puffs says nothing at all: then this long after the request
typedef struct { bool waits, busy, speaking, puffs_since, unanswered, asked; long long since_ms, puffs_quiet_ms, you_quiet_ms; } ma_end_t;
bool ma_end_talk(const ma_end_t *e);
