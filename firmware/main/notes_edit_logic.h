// A line of a list or a note changed, taken out or put back with the Mac off (31 Dec): which line it is, the copy here with that
// done, and the lines that went, kept. The asks themselves wait in remember_logic.h's queue. No hardware (tests/host/test_notes_edit.py)
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "mynotes_logic.h"
#include "remember_logic.h"

// an opened pack with what waits for the Mac done to its lines, in place; its size now. had: as rm_added's
size_t ne_apply(const rm_asks_t *q, bool had, char *b, size_t n, size_t cap);

// ---- which line of a note's text they mean
#define NE_LIKE 4                      // lines in "which one?"
typedef enum { NE_ONE, NE_NONE, NE_SEVERAL, NE_TWICE } ne_which_t;   // TWICE: that very line is in there more than once
typedef struct { int n, len[NE_LIKE]; const char *s[NE_LIKE]; } ne_like_t;   // into text, trimmed
ne_which_t ne_which(const char *text, size_t n, const char *line, ne_like_t *l);
int  ne_times(const char *text, size_t n, const char *line, int ln);   // how often exactly that line is in there
int  ne_mark(const char *line, int n);  // what stands before its words: "- [ ] ", "2. "
// the line with new words: its own mark before them. 0: nothing in it, -1: too long
int  ne_new(char out[RM_EDIT_MAX + 1], const char *line, int n, const char *words);

// ---- the lines that went, newest last: kept NE_DAYS at least, and with no room nothing is taken out
#define NE_KEPT 48
#define NE_DAYS 30
#define NE_FILE_MAX (NE_KEPT * (RM_ADD_MAX + RM_TO_MAX + 60))
typedef struct {
    char op;                           // 'D', 'C'
    int tell;                          // the Mac didn't do it: 1 this (then it goes, once told), 2 putting it back
    long long at;
    char id[RM_ID + 1], by[RM_ID + 1]; // by: what puts it back, still on its way to the Mac
    char to[RM_TO_MAX + 1], text[RM_ADD_MAX + 1];   // as the ask has them
} ne_kept_t;
typedef struct { int n; ne_kept_t k[NE_KEPT]; } ne_keep_t;
size_t ne_write(const ne_keep_t *k, char *out, size_t n);
void   ne_read(ne_keep_t *k, const char *text);
// false: no room, every one is younger than NE_DAYS or still on its way
bool ne_keep(ne_keep_t *k, const rm_asks_t *q, const rm_ask_t *a, long long now);
void ne_drop(ne_keep_t *k, const char *id);
void ne_answer(ne_keep_t *k, const char *id, bool done);   // what the Mac said to one
void ne_settle(ne_keep_t *k, const rm_asks_t *q);          // a "by" that isn't on its way any more (a stop between two files)
int  ne_words(const ne_kept_t *e, bool now, const char **s);   // the line that went, or (now) what stands there instead; its length
// what they want back. "": the newest. Its place, -1: none, -2: several (like: those)
int  ne_back(const ne_keep_t *k, const char *to, const char *words, char *like, size_t n);
int  ne_tell(const ne_keep_t *k);      // one to tell them about, -1: none
