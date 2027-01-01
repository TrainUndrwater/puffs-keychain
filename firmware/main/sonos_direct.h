// sonos_direct: the Music app talks to the Sonos speakers itself, over the home Wi-Fi
// (11 Dec).
// Controls, volume, speakers and what's playing work with the Mac off. The Mac still
// gives album art (resized), the Recent list (it logs what plays all day) and voice.
// Call only from the Music worker task: one request at a time, one socket, PSRAM buffers.
#pragma once
#include "sonos_parse.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "sonos_find_logic.h"

void sd_setup(void);            // the speakers and room remembered on the card
bool sd_known(void);            // speakers were found before, whether they answer now or not
bool sd_ready(void);            // speakers known: the app runs direct
bool sd_refresh(bool fresh);    // rooms and groups (cached ~30 s); finds speakers if none known
// GET /music's answer, built here: {"now":{...},"rooms":[...],"any_playing":...}.
// members = also each grouped speaker's own volume (the Speakers sheet is up).
int sd_summary(char *out, size_t n, bool members);
bool sd_any_playing(void);      // the wake check: is any room playing?
bool sd_act(const char *a, const char *v);          // play, pause, next, prev, vol, shuffle, repeat
bool sd_skip_sent(void);      // the last sd_act was a next or previous that went out: done or not, nothing else may send it again
bool sd_svol(const char *room, int v);              // one speaker's own volume
bool sd_room_in(const char *name, bool in);         // Speakers: in or out of the music (the last pauses)
// A Recent entry, straight on the speakers, in room (where it last played; "" or gone = the
// chosen room). The keychain then controls that room.
// group: "Office|Bedroom|...", the rooms it played on together; they're brought back together
// with room's group first (rooms that are gone skipped; volume never touched). "" = just room.
// NOT_SENT: nothing has been ordered. REFUSED: its speaker said no, all is as it was. ADDING: the list went out and no answer came;
// it may still go in, but nothing starts by itself (sd_play_rest). UNSURE: later than that, it may start. PLAYS: Play was taken
typedef enum { SD_PLAY_NOT_SENT, SD_PLAY_REFUSED, SD_PLAY_ADDING, SD_PLAY_UNSURE, SD_PLAY_PLAYS } sd_play_t;
sd_play_t sd_play(const char *uri, const char *meta, const char *room, const char *group);
sd_play_t sd_play_rest(const char *lead, int songs);   // ADDING, and the list did go in: the old songs (that many) out, and Play
bool sd_select(const char *name);   // the keychain controls this room's group now
int sd_names(const char **out, int max);   // every room's name, as last heard (good until the next sd_refresh)
// The wanted rooms ("Den|Loft") become one group (puffs_sonos.py form_group). The best leader is made ready and asked alone:
// FORMED as soon as it says that it leads and that no room is with it that wasn't asked for. The order may go out then; the others
// join by sd_join_step, before or while the music plays. Exactly them already = nothing is sent. A leader that is silent: the next
// best. A room whose TV is on is left out (its name in tv, if it was to lead). No volume is touched, but with goes_on:
// what plays there already goes on (no new music), and whoever joins it comes in at the group's volume, or gets its own back.
// apart: rooms to ask about first, never to come along; unsure: they couldn't be confirmed out, so the leader is one outside their group
typedef enum { SD_FORMED, SD_FORM_TV, SD_FORM_SILENT, SD_FORM_NOT } sd_form_t;
void sd_take_new(void);            // another request: what the last one took off a TV is forgotten
// take: rooms they named themselves for other music: those play it even when their TV is on ("": none).
// Such a room leads only when no other can. In the group once, it isn't taken again: a TV that comes on after that stays on
sd_form_t sd_form(const char *names, const char *apart, const char *take, bool unsure, bool goes_on, char *tv, size_t n);
// The room that music starts on by itself (31 Dec: some speakers play only when they start first and the others are added after).
// A private setting, a room's name; "": none, and none of this happens. Wherever that room is asked for with others and nothing goes
// on there already, sd_form makes it the leader with nobody else in its group; the others get ready, and join as soon as it plays
void sd_start_on(const char *name);
bool sd_first_here(char *names, size_t n, bool fresh);   // Music's group as it is ("Den|Loft") has that room and others, so it goes by sd_form. fresh: new music, also where something plays
bool sd_first_of(const char *names);
bool sd_first_waits(void);        // it is by itself, and its music isn't heard yet
void sd_first_plays(const char *pos);   // it is (its position then, or NULL), or Play was taken: the others join when its position moves
bool sd_first_going(void);        // ...which hasn't been seen yet
sd_form_t sd_first_over(const char *apart, const char *take, bool unsure);   // it doesn't start: the others, by another leader. It is told to join them till it does, so it never plays something else
bool sd_first_late(void);         // that happened for this request
const char *sd_first_name(void);
void sd_first_new(void);          // another request: it may start first again
void sd_first_back(void);         // nothing was started there: the rooms are together again as they were
void sd_join_hold(int ms);      // no step for that long (a search knows the group by its number, which a join may change); 0: on again. Any task
int sd_join_step(void);           // the worker, whenever it has a moment: ms till the next one, -1: nothing to do
void sd_join_stop(void);          // something else was asked for
void sd_not_with_lead(char *tv, char *late, size_t n);   // their names: left out for their TV; not in yet
void sd_with_lead(int *in, int *all);   // of the rooms asked for, how many are with the leader, as last heard
int sd_lead_ok(char *group, size_t n);  // right before an order. 1: it leads, that is its group's id; 0: not so, or a room to ask about first is with it; -1: no answer
bool sd_lead_wired(void);
bool sd_group_muted(bool *plays);   // right after sd_lead_ok, for the silent test: every room in that group says that it is muted and that nothing plays
int sd_zones(sp_zone_t *out, int max, char *room, size_t n);   // the rooms as last heard, and the one Music controls. Any task
bool sd_start(const char *lead);  // Play, once, on what that leader has loaded
int sd_zero(const char *names, int *of, int *muted, char *out, size_t n);   // how many of these rooms (sd_silent) are at 0 or muted; out: their names, for the screen only
// The group leader (a uuid; NULL: Music's room's) leads hands that over to the best of its own rooms (sp_pick_lead), if that
// is another one and nothing plays: the same rooms, one command, no volume. LOST: neither says that it leads, start nothing
typedef enum { SD_LEAD_KEPT, SD_LEAD_MOVED, SD_LEAD_LOST } sd_lead_t;
sd_lead_t sd_lead_better(const char *leader);
void sd_lead_failed(const char *leader);   // it took an order and loaded nothing: not the leader again for some hours. Worker only
// What the group Music controls was last told to play (a playlist, an album, a station), from its leader's own event: its
// link and metadata, whole. false: nothing named, no answer, or a call is on. Takes up to ~5 s. Worker only
bool sd_enqueued(char *uri, size_t un, char *meta, size_t mn);
bool sd_enqueued_at(const char *lead, char *uri, size_t un, char *meta, size_t mn);   // ... that leader (its id), not the room shown
bool sd_enqueued_of(const char *ip, char *tx, size_t tn, char *rx, size_t rn, int wait_ms, char *uri, size_t un, char *meta, size_t mn);   // the same of this speaker, with the caller's buffers. Any task
const char *sd_enqueued_why(void);   // why not, for the log; no names
int sd_group_names(char *out, size_t n, char *lead, size_t ln, char *ip, size_t in);   // "Den|Loft", its leader first and its address
// Rooms that must stay quiet ("Den|Loft") while want ("Attic|Pantry"; NULL: Music's group) plays: each one that sits in a group
// with a wanted room leaves it, handing the lead on first if it leads, and stands still after. One that is apart is left alone,
// whatever it plays. No volume, no mute. false: not sure of one of them, so nothing may start
bool sd_leave_out(const char *names, const char *want);
// ...and one of them joins after all (they said yes): with, a room of that music, still plays; this one is at the group's volume
// before it joins (set and read back; never unmuted)
typedef enum { SD_BROUGHT, SD_BRING_OVER, SD_BRING_TV, SD_BRING_LEVEL, SD_BRING_NOT } sd_bring_t;   // OVER: that music has stopped. LEVEL: not sure how loud
sd_bring_t sd_bring(const char *name, const char *with);
int sd_group_of(const char *room, char *out, size_t n, bool *plays);   // "Den|Loft": room's group ("": Music's), asked now, and whether it plays. 0: not known
bool sd_pause_rooms(const char *names);          // once for each group they are in
bool sd_vol_rooms(const char *names, int by);   // several rooms ("Den|Loft") louder or quieter by so much, in proportion. false: one or more didn't change
bool sd_svol_by(const char *room, int by);       // one speaker louder or quieter, within its own limit
bool sd_group_exact(const char *names, char *out, size_t n);   // these rooms ("Den|Loft"; "": the chosen one's group) are one group already, with nobody else in it: its id, as last read. Asks nothing
bool sd_group_id(char *out, size_t n);   // the chosen room's group, asked now: the id Sonos' cloud knows it by (sonos_find.c)
bool sd_tv_on(void);              // the chosen room's group plays a TV that is on: its source, and a signal comes in
// Questions to a leader that stay open till it is free to answer (it loads music): each on its own connection. wait: 1 it speaks again
// (all are closed), 0 not yet, -1 none is open
#define SD_HOLDS 2
bool sd_hold_ask(int i, const char *lead);
int sd_hold_wait(int wait_ms);
void sd_hold_drop(int i);
int sd_mute_ask(const char *ip);      // the silent test's own: one question about its mute, left open. A socket, or -1
int sd_mute_said(int s);              // 1 muted, 0 not, -1 no answer will come, -2 not yet. All but -2 close it
void sd_mute_drop(int s);
bool sd_awake(const char *lead);   // does that leader answer at all? One question, and none to another room
bool sd_mark(sf_mark_t *m, const char *lead);   // this leader (its id; NULL: the chosen group's), read now: its state, what it is set to, its queue. false: not all of it answered
bool sd_silent(const char *names);   // every one of these rooms ("Den|Loft"; NULL: the chosen group) is at volume 0 or muted. Only reads
void sd_ask_again(void);          // one unanswered question kept the speakers unasked for 30 s: not now
const char *sd_miss(void);     // why the last question had no good answer, for the log ("": none since the clear); no names
void sd_miss_clear(void);
const char *sd_room(void);      // the room the keychain controls (what errors name)
bool sd_nothing_loaded(void);     // the last Play found nothing to play (empty queue): replay a Recent entry
bool sd_refused(void);            // the last request was answered with a refusal (not just unreachable)
void sd_learn(const char *const *ips, int n);       // addresses the bridge knows (when it's up)
bool sd_heap_ok(void);          // internal RAM above the floor: safe to open a socket
void sd_bufs_idle(void);        // the worker, every pass: the ~47 KB of buffers go once unused a while (27 Dec)
