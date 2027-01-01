// "Add milk to the shopping list", "add to my note about the garden: ..." with the Mac off (31 Dec): what was asked, and which
// list or note it is. Kept in remember_logic.h's queue. No hardware (tests/host/test_notes_add.py)
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "remember_logic.h"

#define NA_LIKE 4                      // names in "which one?"
#define NA_SAID 900

// their own words (a lookup without a tool): 'a' add, 'x' change or take away (Puffs can't), 0 neither
typedef struct {
    char to[RM_TO_MAX + 1];            // "shopping list", "note about the garden"; "": they didn't say
    char text[NA_SAID];                // a line for each thing; "": they didn't say
    char t[NA_SAID];                   // the work's own
} na_ask_t;
char na_route(const char *words, na_ask_t *a);

// ---- which one: na_find, na_see for every note of the copy, then na_which
typedef struct { int best, n; char path[NA_LIKE][RM_TO_MAX + 1]; bool longer; } na_like_t;
typedef struct {
    char kind;                         // 'L' a list, 'N' a note, 0: they didn't say
    bool fresh, a_new;                 // "new ..." (name[1] is without it), "a new ..."
    char name[2][RM_TO_MAX + 1];
    na_like_t like[2];
} na_find_t;
typedef enum { NA_ONE, NA_NEW, NA_NONE, NA_SEVERAL, NA_NAME, NA_LONG } na_which_t;   // NAME: no name given. LONG: its path doesn't fit
void na_find(na_find_t *f, const char *to);
void na_see(na_find_t *f, const char *path, int n);
// op and to: as rm_add wants them. NA_NEW: a list that list_add makes (puffs_tools.py _list_path). box: a list with a name list_add
// wouldn't find, so it goes as a note's line. answer: to "which one?", so one that is only like it will do
na_which_t na_which(const na_find_t *f, bool answer, char *op, char to[RM_TO_MAX + 1], bool *box);
bool na_inside(const char *a, const char *b);             // every telling word of a is one of b's
size_t na_squash(char *out, size_t n, const char *s, int sn);   // its letters and digits only
void na_names(const na_find_t *f, char *out, size_t n);   // those it could be: "Groceries, Groceries for camp"
void na_title(char *out, size_t n, char op, const char *to);   // for their screen: "Shopping"
