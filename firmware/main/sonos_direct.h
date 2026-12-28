// sonos_direct: the Music app talks to the Sonos speakers itself, over the home Wi-Fi
// (owner, 11 Dec 8:47: "ideally this bypasses my mac for the majority of things").
// Controls, volume, speakers and what's playing work with the Mac off. The Mac still
// gives album art (resized), the Recent list (it logs what plays all day) and voice.
// Call only from the Music worker task: one request at a time, one socket, PSRAM buffers.
#pragma once
#include <stdbool.h>
#include <stddef.h>

void sd_setup(void);            // the speakers and room remembered on the card
bool sd_ready(void);            // speakers known: the app runs direct
bool sd_refresh(bool fresh);    // rooms and groups (cached ~30 s); finds speakers if none known
// GET /music's answer, built here: {"now":{...},"rooms":[...],"any_playing":...}.
// members = also each grouped speaker's own volume (the Volume panel is open).
int sd_summary(char *out, size_t n, bool members);
bool sd_any_playing(void);      // the wake check: is any room playing?
bool sd_act(const char *a, const char *v);          // toggle, play, pause, next, prev, vol, shuffle, repeat
bool sd_svol(const char *room, int v);              // one speaker's own volume
bool sd_toggle_room(const char *name);              // Speakers: in or out of the music (the last pauses)
// A Recent entry, straight on the speakers, in room (where it last played; "" or gone = the
// chosen room). The keychain then controls that room.
// group: "Office|Bedroom|...", the rooms it played on together; they're brought back together
// with room's group first (rooms that are gone skipped; volume never touched). "" = just room.
bool sd_play(const char *uri, const char *meta, const char *room, const char *group);
bool sd_select(const char *name);   // the keychain controls this room's group now
bool sd_group_id(char *out, size_t n);   // the chosen room's group, asked now: the id Sonos' cloud knows it by (sonos_find.c)
bool sd_tv_on(void);              // the chosen room's group plays a TV that is on: its source, and a signal comes in
void sd_ask_again(void);          // one unanswered question kept the speakers unasked for 30 s: not now
const char *sd_miss(void);     // why the last question had no good answer, for the log ("": none since the clear); no names
void sd_miss_clear(void);
const char *sd_room(void);      // the room the keychain controls (what errors name)
bool sd_nothing_loaded(void);     // the last Play found nothing to play (empty queue): replay a Recent entry
bool sd_refused(void);            // the last request was answered with a refusal (not just unreachable)
void sd_learn(const char *const *ips, int n);       // addresses the bridge knows (when it's up)
bool sd_heap_ok(void);          // internal RAM above the floor: safe to open a socket
void sd_bufs_idle(void);        // the worker, every pass: the ~47 KB of buffers go once unused a while (27 Dec)
