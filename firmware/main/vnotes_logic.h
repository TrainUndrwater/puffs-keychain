// vnotes_logic.h: voice notes' plain arithmetic and wording, no ESP-IDF and no LVGL (tests/host/test_vnotes_logic.py).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define VN_BARS 42          // a note page's wave
#define VN_ID_MAX 40        // "20261226T191500Z_note", the recording's file name without .wav

// How a recording ended. The words are the log line's (tools/harness reads them): never renumber without vn_end_name.
typedef enum { VN_END_STOP, VN_END_LIMIT, VN_END_CARD, VN_END_BATTERY, VN_END_OFF, VN_END_RESTART } vn_end_t;
const char *vn_end_name(vn_end_t e);

// Where a note stands. SAVED: on the card, the Mac hasn't taken it. WRITING: the Mac has it. DONE: title, summary and
// transcript are here. EMPTY: the Mac heard no words. The number is stored in the note's file.
typedef enum { VN_SAVED, VN_WRITING, VN_DONE, VN_EMPTY } vn_state_t;

// "0:48", "18:42", "1:02:03"
void vn_dur(char *out, size_t n, uint32_t secs);
// "Today, 2:10 PM", "Yesterday, 9:02 AM", "Tue, 3:00 PM" (under a week), "Dec 3, 3:00 PM"; "" when at is 0 (no clock yet)
void vn_when(char *out, size_t n, time_t at, time_t now);
// a card's grey line: when + what's left to do, or where the note stands
void vn_meta(char *out, size_t n, vn_state_t st, const char *when, int todos_left);

// The whole recording's shape in VN_BARS bars, however long it runs: full, neighbours merge and each cell covers twice as
// much, so a two-hour meeting costs what a ten-second note does.
typedef struct { uint8_t cell[VN_BARS * 2]; int n; uint32_t per, got; uint8_t peak; } vn_wave_t;
void vn_wave_reset(vn_wave_t *w);
void vn_wave_add(vn_wave_t *w, float dbfs);        // one per ~20 ms of sound
void vn_wave_bars(const vn_wave_t *w, uint8_t bars[VN_BARS]);   // 0..100
int vn_level(float dbfs);                          // -60 dBFS and under = 0, -12 and over = 100

bool vn_id_ok(const char *id);                     // our own names only: it becomes a path
// "Take a voice note", "record this meeting", "start a voice memo": a plain request to start one. A question about past
// notes ("what was in my last voice note") is not.
bool vn_wants_note(const char *said);

typedef struct {
    char id[VN_ID_MAX];
    bool chat;              // asked for in chat (else the app's own button)
    vn_end_t end;
    uint32_t rec_ms, pause_ms, lost_ms;
    float peak_db;
    bool saved;
    int64_t at;             // when it began, 0 with no clock
    uint8_t bars[VN_BARS];
} vn_rec_t;
// "vnote id=... from=app end=stop rec_s=12.3 pause_s=0.0 lost_ms=0 peak_db=-14 saved=yes": never what was said
void vn_log_line(char *out, size_t n, const vn_rec_t *r);
