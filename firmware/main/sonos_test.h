// The silent test of music requests (30 Dec): one signed message, one run.
// It saves how the speakers are, mutes the rooms, asks for music through the same code as a request after a talk, proves that it
// plays, stops it and puts everything back. What is saved stays on the card and on the Mac until every room is back: a restart, or
// the Mac when Puffs is gone, finishes it (companion/puffs_sonos_test.py). It never sets a volume, and starts nothing by itself.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define ST_FILE STORAGE_ROOT "/puffs/sonostest.txt"
#define ST_LIST "Restored queue "                  // + the run's id: the Sonos playlist that keeps a queue meanwhile. Never a Recent entry
bool sonos_test_begin(const char *msg, char *why, size_t n);   // POST /api/musictest: lines "key=value". false: why it doesn't run
void sonos_test_boot(void);                        // the music worker, once Wi-Fi and card are there: an unfinished run is put back first
bool sonos_test_on(void);                          // a run, or its putting back: what plays is no one's music
bool sonos_test_asks(void);                        // its request is being made (music.c: no card, no Recent entry instead, no waiting for a call)
int  sonos_test_head(int normal);                  // ms the others get to join before the search
bool sonos_test_late(void);                        // the others join after the order
const char *sonos_test_lead(void);                 // the room that is to lead, or ""
bool sonos_test_held(void);                        // it has stopped: see music_test_held
void sonos_test_person(void);                      // somebody's own music plays where its request was about to change something: it stops, and that goes on
bool sonos_test_own(const char *ip, const char *args);   // is that one of its own rooms, and does this put it with none but those? Else its request sends it nothing
bool sonos_test_may(const char *ip, bool plays, const char *lead, const char *head);   // may its request regroup that speaker, with this leader now ("": its own)? false: a person plays there, or has just made that group
bool sonos_test_told(const char *ip, const char *action, const char *args);   // its request is about to regroup that speaker: what else changes a group is a person's doing
bool sonos_test_leaves(char what, const char *ip);                 // the last word, with the connection open and nothing of it sent yet: may this go out? 'O' an order, 'P' Play, 'G' anything else that changes a speaker. It is on record as gone before the stop is looked at, and the stop looks after it has stopped: one of the two always sees the other
void sonos_test_asked(const char *ip, const char *action, int64_t at, int status, void *http);   // for the test's record: its request has asked this at `at`; status: the answer's, 0: none
bool sonos_test_going(const char *group);          // its order is about to go to that group. false: it couldn't be put on record, so it doesn't
void sonos_test_lifted(void);                      // before the order: not every room is muted, so none goes out
const char *sonos_test_still(void);                // a room that is still muted after minutes, to be told; NULL: none
// music.c's side
const char *music_test_ask(const char *room, const char *said, const char *query, char *text, size_t n);
void music_test_drop(void);                        // nothing more is ordered or joined for it. Any task
bool music_test_leaves(void);                      // sonos_find.c's order: the same for it (true: it isn't the test's)
bool music_test_mine(void);                        // what runs right now is the test's own request, not somebody's
bool music_test_held(void);                        // the test has stopped, and its request hasn't seen it yet: it changes nothing any more (sonos_direct.c). Everything else may
void music_test_over(const char *room);            // the worker lets go of its rooms, and controls this one again
void music_test_mark(void);                        // a run begins
bool music_test_other(void);                       // something else was asked for since then: by a person, so that goes first
bool music_test_other_on(void);                    // and it is still on its way
bool music_test_pressed(void);                    // it was told to play once more: Sonos' own word for that order may still come
int sonos_state(const char *st);                  // a speaker's own word: 0 stands, 1 plays, 2 changes; -1: that isn't one
bool music_test_job(void);                         // what the worker does right now was asked by the test's request, also when that is over
int64_t music_test_order(char *lead, size_t n);    // when its latest order went out (0: not yet), and the leader that was looked at last
int64_t music_test_other_order(char *lead, size_t n);   // the same of somebody's own requests
