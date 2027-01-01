// A place's card in a call Puffs runs itself comes once the place has been said, under the words (the Mac's rule since
// 31 Dec: a card sent first stood where the answer's text belonged; companion/puffs_ahead.py AfterWords):
// a short line first, so the card has its own answer to stand in and the words stay; the card alone when they are talking already.
// A talk that ends first shows none; one card a place. No hardware in here (tests/host/test_place_after.py).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PA_LINE       "Here's the spot:"
#define PA_QUIET_MS   1200      // named, and nothing more said for this long
#define PA_UNNAMED_MS 2500      // said something else
#define PA_GAP_MS     300       // the screen takes a card before a line that comes with it
#define PA_UP         6         // places shown in this call, so none comes twice

typedef struct {
    bool on, theirs, lined, must;
    char name[64], said[512];   // what Puffs has said since the card was asked for (its end, if it is long)
    int64_t since;
    uint32_t up[PA_UP];
    int up_n;
} pa_t;
typedef enum { PA_WAIT, PA_SAY_LINE, PA_SHOW } pa_act_t;

void pa_begin(pa_t *p);                                           // a call begins
// its card waits from now. false: it was shown in this call already, or it waits already. must: only ever once it is named (a place
// that is told of, not asked for: perhaps they want something else)
bool pa_hold(pa_t *p, const char *name, bool must, int64_t ms);
void pa_words(pa_t *p, bool you, const char *t, int64_t ms);      // each piece of the talk's words, as it comes
pa_act_t pa_tick(pa_t *p, bool looking, int64_t ms);              // PA_SHOW: now, and it is over. looking: something is still being looked up
bool pa_named(const char *text, const char *name);                // the way people say it: "Blue Teapot" for "The Blue Teapot Sampleton"
