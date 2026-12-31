// The Recent list with the Mac off: what a speaker says it was told to play becomes an entry of Puffs' own, kept on the
// card and shown with the Mac's list, newest first, until the Mac has it too. Text only: no hardware, no heap, and the
// list is never built in memory (its strings would land in internal RAM). tests/host/test_recents_no_mac.py
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RL_MINE 8                // Puffs' own entries kept
typedef struct {
    const char *uri, *meta;      // as the speaker says them: enough to play it again
    const char *room, *group;    // its leader; every room with it, "Den|Loft"
    const char *ip;              // the speaker, for its own picture link
    int64_t t;                   // when, unix seconds
} rl_new_t;

// An event's body (changed in place) -> the playlist, album or station the speaker was last told to play.
// false: none, or one that doesn't fit whole (part of a link plays nothing)
bool rl_event(char *body, char *uri, size_t un, char *meta, size_t mn);
// ... -> one entry as the Mac writes them. 0: no name, or it doesn't fit
int rl_entry(char *out, size_t n, const rl_new_t *r);
// entry first in {"items":[...]} (or ""); the same link or name goes, and the oldest past RL_MINE or n
bool rl_add(const char *list, const char *entry, char *out, size_t n);
// The Mac's list and Puffs' own as one: the newest first, each once. now: for "5 min ago" (0: left as they are).
// live: the Mac's is from now, so what it says plays does. max entries, and no more than fit whole. -> how many
int rl_merge(const char *mac, const char *mine, int64_t now, bool live, int max, char *out, size_t n);
// a cover's own link, by its short id. false: none
bool rl_link(const char *list, const char *art, char *out, size_t n);
// A cover that isn't on a speaker: only a music service's own picture server, by name, over https. out: the address to
// ask, Apple's "{w}x{h}" filled in. false: anywhere else, or it doesn't fit
bool rl_outside(const char *url, char *out, size_t n);
