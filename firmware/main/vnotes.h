// vnotes.h: voice notes' store: what's been recorded, what the Mac wrote about it, and playing it back. The
// recorder itself is audio.c; the screens are vnotes_app.c.
//
// On the card: /puffs/inbox/<id>.wav until the Mac has it, then /puffs/notes/<id>.wav (kept to play back), and
// /puffs/notes/<id>.vn: one JSON line with what a list card needs, then a second with the rest, so the list never reads a
// transcript. Every card read and write is on this file's own task, never LVGL's or the main loop's.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "vnotes_logic.h"

#define VN_MAX     30     // the list keeps the newest; the Mac has them all
#define VN_TODOS   12
#define VN_TITLE   80

typedef struct {
    char id[VN_ID_MAX], title[VN_TITLE];
    int64_t at;
    uint32_t secs;
    uint8_t state;        // vn_state_t
    uint8_t left;         // to-dos not done
} vn_item_t;

typedef struct {
    vn_item_t it;
    char *summary, *transcript, *todo[VN_TODOS];   // UTF-8, "" when there is none
    bool done[VN_TODOS];
    int todos;
    uint8_t bars[VN_BARS];
    bool audio;           // there is something to play
} vn_note_t;

void vnotes_start(void);                 // once, at boot, before anything can record (starts no task until needed)
void vnotes_recovered(const char *file, long bytes, bool kept);   // storage.c at boot: Puffs restarted mid-recording. Logged like
                                         // any other; the Mac writes it up and its page comes back (from_mac)
void vnotes_want_list(void);             // the app opened: read the cards if they never were
int  vnotes_waiting(void);               // recordings the Mac hasn't taken: said in every check-in with it (mac_status.c)
void vnotes_recount(void);               // one just left the card's inbox
bool vnotes_listed(void);                // they are
int  vnotes_list(vn_item_t *out, int cap);   // newest first
uint32_t vnotes_rev(void);               // moves whenever the list, or the note that's open, changed
void vnotes_open(const char *id);        // reads one whole; "" lets it go
vn_note_t *vnotes_opened(void);          // once read, yours (vnotes_free); NULL: not yet
void vnotes_free(vn_note_t *n);
void vnotes_tick_todo(const char *id, int i, bool done);   // kept here and told to the Mac
bool vnotes_result(vn_rec_t *out);       // a recording just ended: once each

// The Mac's word on a note (POST /api/vnote): {"id", "state": "writing"|"done"|"empty", "title", "summary", "transcript",
// "todos": [{"t", "done"}], "at", "secs"}. false: not one of ours, or not JSON
bool vnotes_from_mac(const char *json);
bool vnotes_keep_audio(const char *file);   // the Mac has collected this recording: it moves to notes/. false: not a note

// ---- playing (one at a time; any ask, call, recording or alert's voice stops it)
bool vnotes_play(const char *id, uint32_t from_ms);   // false: Silent is on, or something else is using the speaker
void vnotes_play_stop(void);
bool vnotes_playing(void);
uint32_t vnotes_play_ms(void);           // where it is, or where it stopped
bool vnotes_play_ended(void);            // it ran to the end (cleared by the next play)
