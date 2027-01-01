// Reminders and timers kept on Puffs (remind.h): the parts that need no hardware (tests/host/test_reminders.py)
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RL_MAX      20             // kept at once, those shown and not yet put away too
#define RL_TEXT_MAX 80             // bytes, cut on a letter
#define RL_WHEN_MAX 96
#define RL_FILE_MAX (RL_MAX * (RL_TEXT_MAX + 64) + 16)
#define RL_SAID_MAX 960            // an answer: the Mac takes 1000 letters of it
#define RL_CLOCK_OK 1735689600LL   // the clock is set
#define RL_LATE_S   300            // later than this (Puffs was off): no sound
#define RL_HOLD_S   120            // the most a talk, a recording, an install or the silent test holds one back
#define RL_QUIET_S  15             // the next one so soon after one that was heard or felt: only its card
#define RL_SNOOZE_S 600
#define RL_BOOT_S   12             // deep sleep ends this much before one is due: the start takes that long

typedef struct { int16_t y; int8_t mo, d, h, mi; } rl_wall_t;
typedef struct {
    int64_t at;                    // when (epoch s)
    uint32_t id;                   // when it was made (epoch s), or the next free number
    int32_t secs;                  // 'T': how long it was set for
    char kind;                     // 'W': a time on the clock (wall), 'T': so long from then
    bool shown;                    // its card is up, not put away yet
    bool here;                     // made or moved since the start: a timer that follows when the clock is put right. Not in the file
    rl_wall_t wall;                // 'W': as asked for, so 8:00 stays 8:00 over a clock change. 'T': none for a timer, its time for a reminder
    char text[RL_TEXT_MAX + 1];    // "": a timer without a name
} rl_item_t;

// ---- the file: one line each; one that isn't right is left out. How many
int  rl_read(const char *file, rl_item_t *it, int max, int *bad);
size_t rl_write(const rl_item_t *it, int n, char *out, size_t cap);   // 0: no room
void rl_clean(char *out, size_t n, const char *text);                 // one line, letters whole, no spaces around it

// ---- times
int64_t rl_epoch(rl_wall_t w);     // of a local time. Skipped in spring: as much after the gap; twice in autumn: the first
typedef enum { RL_OK, RL_NO_TIME, RL_BAD, RL_PAST, RL_FAR, RL_REPEAT } rl_when_t;   // NO_TIME: a day at most, no hour
rl_when_t rl_when(const char *when, int64_t now, rl_item_t *it);      // "in 20 minutes", "at 5", "tomorrow 8 am", "Jan 5 9:30", "2027-01-05 09:30": at, kind, wall
void rl_say_time(char *out, size_t n, int64_t at, int64_t now);       // "5:00 PM today"
void rl_say_left(char *out, size_t n, int64_t s);                     // "1 hour 5 minutes"
rl_wall_t rl_wall(int64_t at);
bool rl_timer(const rl_item_t *it);
bool rl_quiet(int64_t at);         // 9:30 PM to 7 AM (cam_quiet_hours)

// ---- what they said (a lookup's words): 's' set, 't' a timer, 'l' which ones, 'c' cancel, 'a' cancel all
typedef struct { char act, only; bool repeat, alarm; char when[RL_WHEN_MAX], text[RL_TEXT_MAX + 1]; } rl_ask_t;   // only: 't' timers, 'r' reminders, 0
void rl_route(const char *words, rl_ask_t *a);
bool rl_left_ask(const char *words);   // "how long is left": theirs only while there is one

// ---- the list
int  rl_waiting(const rl_item_t *it, int n);
int64_t rl_next(const rl_item_t *it, int n);                          // the next one due, 0: none
int  rl_match(const rl_item_t *it, int n, const char *words, const char *when, char only, int64_t now, uint32_t *ids);   // those it could mean
void rl_list(char *out, size_t cap, const rl_item_t *it, int n, const uint32_t *ids, int k, int64_t now);   // ids NULL: all that wait, the soonest first
int64_t rl_deep_s(int64_t next, int64_t now, int64_t most);           // deep sleep's own timer (s); most 0: none set
bool rl_deep_up(int64_t next, int64_t now);                           // it woke for one: stay up

// ---- going off
typedef struct {
    int64_t at, now, held_s;       // held_s: how long something has held it back
    bool talk, rec, install, test, silent, moving;   // moving: a finger, or a screen on its way
    int64_t since_s;               // since the last one that was heard or felt, -1: none
} rl_due_t;
typedef struct { bool show, sound, buzz, wake; const char *why; } rl_go_t;   // why: what holds it, or how it goes, for the log
rl_go_t rl_go(const rl_due_t *d);
void rl_line(char *out, size_t n, const rl_item_t *it);                  // ...and what's under it
void rl_title(char *out, size_t n, const rl_item_t *it, int64_t now); // the card's: "Reminder", with its time once late
void rl_unsay(char *s);            // a kit from before: its voice said that Puffs has none

#define RL_TOOL "reminder"
#define RL_TOOL_JSON \
    "{\"type\":\"function\",\"name\":\"" RL_TOOL "\",\"description\":\"Reminders and timers, kept on Puffs. Not repeating ones. when: " \
    "their own words for it in English ('in 20 minutes', 'at 5', 'tomorrow 8 am'), never your guess of am or pm (bare 1-6 is pm, 12 noon); or YYYY-MM-DD HH:MM; empty if they " \
    "gave none. cancel: text or when tells which one.\",\"parameters\":{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\"," \
    "\"enum\":[\"set\",\"timer\",\"list\",\"cancel\",\"cancel_all\"]},\"when\":{\"type\":\"string\"},\"text\":{\"type\":\"string\"," \
    "\"description\":\"what about, a few words, else empty\"}},\"required\":[\"action\",\"when\",\"text\"],\"additionalProperties\":false},\"strict\":true}"
