// Which speakers were meant, worked out on Puffs with the Mac off: "upstairs" (a group they named, kept by the Mac and
// copied here once), "everywhere but the Den", "Den and Loft", "kitchen". No hardware (tests/host/test_rooms_no_mac.py).
// Never a guess: a word that fits no room, or two, picks nothing, and the answer asks which.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The Mac grouped the rooms already and names their leader: that group as it is, never one room out of it
#define SR_AS_GROUPED '@'
#define SR_TAKE       "!"        // after it: they named that room themselves, so its TV may be on
#define SR_NAMES_MAX  1024       // "Den|Loft|...": every room there can be, whole
#define SR_GROUPS_MAX 1024       // the Mac's named groups, one a line: "upstairs!Den" (all but), "work=Loft|Den"

typedef enum { SR_OK, SR_NO_ROOM, SR_UNCLEAR, SR_NONE_LEFT } sr_t;
typedef struct {
    uint32_t want;               // bit i: names[i]
    uint32_t named;              // those of want said by their own name, not only as part of a group or of all
    bool one;                    // one room, by its own name
    int off;                     // rooms of a kept group that aren't there now
    char what[48];               // the word that fits none, or more than one
} sr_pick_t;
sr_t sr_pick(const char *said, const char *const *names, int n, const char *groups, sr_pick_t *out);
bool sr_groups_ok(const char *line);   // what the Mac sent is such a list ("" too: none)
// Rooms to ask about first (29 Dec: a group asks before it includes one): "Den|Loft", the owner's own private list from the
// Mac. A group or "everywhere" never plays there by itself. gone: how many of them aren't among the rooms
uint32_t sr_ask_first(const char *list, const char *const *names, int n, int *gone);
bool sr_heard(const char *said, const char *name);        // their own words hold this room's name, or a word of it
// What their own words do with names[room] beside a group or "everywhere" (29 Dec: "upstairs, including the bedroom" is a yes
// to it): 1 in ("including", "and", "with", "even", "too"), -1 out ("but not", "except", "without"), 0 not said, or not clearly
int sr_with(const char *said, const char *const *names, int n, int room, const char *groups);
// When names[room] is the only room asked for: 1 they named it as the place, -1 they said no to it ("don't play in the den",
// "leave the den out"), 0 not said, or not clearly. "Not too loud in the den" is no no
int sr_only(const char *said, const char *const *names, int n, int room, const char *groups);
uint32_t sr_group_said(const char *said, const char *const *names, int n, const char *groups);   // the one group in their words, not said no to; 0: none
bool sr_no(const char *said);                             // a clear no is in it: "no", "don't", "leave it out" (30 Dec: a no only GPT heard isn't one)
// Their own words let every room of list ("Den|Loft") in, as an answer to "Include the Den too?": a yes, or its name with a word
// like "include", "add" or "too". A question, a no, or anything less clear: false, and it stays out
bool sr_lets_in(const char *said, const char *list);
bool sr_yes(const char *said);                            // no more than a yes to what was just asked
void sr_the_rooms(const char *list, char *out, size_t n);  // "the Den and the Loft"
void sr_without(char *names, const char *list);           // "Den|Loft|Attic" without those of list
int sr_group_names(const char *groups, char *out, size_t n);   // "upstairs, work", for the answer that asks
