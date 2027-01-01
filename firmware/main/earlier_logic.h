// What was said in the talk just before, for a talk Puffs runs itself (31 Dec): the end of Messages' history by the Mac's
// own rule (companion/puffs_live_memory.before, puffs_live.earlier_and_now) or tighter. Pure C (tests/host/test_earlier_talk.py).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EARLIER_WINDOW_S  (15 * 60)    // the bridge's memory_minutes: older, or a pause this long, ends what is remembered
#define EARLIER_TURNS     6            // exchanges: the least any of the Mac's brains keeps
#define EARLIER_CHARS     600          // of each side (MOST_CHARS)
#define EARLIER_SIDE_MAX  900          // ...and bytes: the newest exchange always fits
#define EARLIER_WORDS_MAX 2048         // bytes of all of them
#define EARLIER_MAX       (EARLIER_WORDS_MAX + 512)   // with the words around them
#define EARLIER_READ      (8 * 1024)   // of the file's end

typedef struct { int lines, bytes, min; } earlier_n_t;   // for the log: counts only. min -1: nothing carried

// buf: n bytes of the file's end (changed in place), room for a NUL after them; cut: they begin mid-file. mail, cams: may
// words about mail and the calendar, about the cameras and alerts, be passed on. Only exchanges marked as a talk's ("G"):
// an ask's may hold what the Mac keeps from OpenAI. Returns out's length, 0: nothing
size_t earlier_text(char *buf, size_t n, bool cut, int64_t now, bool mail, bool cams, char *out, size_t cap, earlier_n_t *got);
