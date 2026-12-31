// Music asked for in the same words again starts what those words led to before, without a search (30 Dec). Only numbers are
// kept, on Puffs' card: a fingerprint of the words, and of the link and name that the speaker itself reported. What they stand for is
// looked up in Recent, so an entry that is gone there is gone here too. No hardware, no heap. tests/host/test_wishes.py
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WI_MAX   50              // wishes kept; the one unused for longest goes
#define WI_EACH  3               // entries for one wish
#define WI_TEXT  (24 + WI_MAX * 128)
typedef struct { uint32_t uri, title, at; } wi_one_t;   // at: the order they played in, 0: none
typedef struct { uint32_t words; unsigned since; wi_one_t e[WI_EACH]; } wi_t;   // since: started without a search that many times in a row
typedef struct { uint32_t seq; int n; wi_t w[WI_MAX]; } wi_all_t;

void wi_read(wi_all_t *a, const char *text);          // anything that isn't whole is left out
bool wi_write(const wi_all_t *a, char *out, size_t n);
bool wi_else(const char *words);                      // "something else", "a different one", "new": always searched for
int wi_known(const wi_all_t *a, uint32_t words, wi_one_t out[WI_EACH]);   // -> how many (0: a new wish)
// have[i]: that one is in Recent now. -> which one to start, -1: search (none, or it is time for something new)
int wi_pick(const wi_all_t *a, uint32_t words, const bool have[WI_EACH]);
void wi_started(wi_all_t *a, uint32_t words, int i);  // that one was sent
void wi_note(wi_all_t *a, uint32_t words, uint32_t uri, uint32_t title, bool searched);   // it played on: kept
void wi_drop(wi_all_t *a, uint32_t words, uint32_t uri, uint32_t title);   // stopped or changed soon: forgotten
