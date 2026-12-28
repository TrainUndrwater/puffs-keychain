// ota_space_logic.h: an install never fails on memory (27 Dec: de8f9f7 turned every install down, "no memory", so it
// couldn't be replaced over Wi-Fi). Once an install is taken: what's open closes, the face's frames, its read-ahead,
// the bar's glass copy, Alerts' picture, the call's kept buffers and the last-resort block go first; then the
// download's pieces, the biggest the room allows (two of 256 KB down to one of 4 KB); none even then: one restart, a
// flag kept over it, and the offer taken right after boot. And "push now" (the owner said push, tools/puffs_ota.py
// --now): taken at once though touched a moment ago (Music or a sheet closed for it), never in a call, a recording,
// a camera clip, or below the battery limit (ota.c). Pure logic, host-tested (tests/host/test_ota_space.py).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OTA_PIECE_BIG   (256 * 1024)   // the bridge's most per piece (puffs_ota_relay.CHUNK_MAX)
#define OTA_PIECE_MIN   (4 * 1024)     // the smallest piece asked for (~470 requests for a 1.9 MB build)
#define OTA_FINGER_MS   400            // a touch this recent: a finger is down now (27 Dec: no 2-minute wait)
#define OTA_TAKE_MAGIC  0x4F544152u    // "OTAR": the RTC flag holds a build to take right after the restart

// the piece size at step i of the ladder (256, 128, 64, 32, 16, 8, 4 KB); 0 past the end
int ota_piece_size(int step);
typedef void *(*ota_get_fn)(size_t n);
typedef void (*ota_drop_fn)(void *p);
// The download's buffers (each piece + 1 byte): two of 256 KB, else the biggest size with two (overlapped) or one.
// Returns the piece size (0: not even OTA_PIECE_MIN; *buf and *buf2 NULL).
int ota_take_pieces(ota_get_fn get, ota_drop_fn drop, char **buf, char **buf2);
// NULL: the install may start. Else buf with the reason. push: only a call, a recording, a clip turn it down.
const char *ota_refuse(char *buf, size_t n, bool push, int64_t idle_ms, bool screen_awake, bool music_open, bool live_busy,
                       bool talk_busy, bool clip_playing, bool note_recording);
// An install taken may have all of the room (the face's frames too): pushed, or untouched for 2 min, or resting
bool ota_take_room_all(bool push, bool screen_awake, int64_t idle_ms);
// No piece even after the room was made: restart once for this build (never twice, never in a call or a recording)
bool ota_restart_for_room(bool have_piece, bool restarted_for_it, bool busy);

// The face during an install (28 Dec: home showed no face for ~30 s while the download held its two frame blocks, with
// ~2 MB of PSRAM free). Tried in turn, borrowing the frames only when nothing else gave a piece (an install never fails
// on memory):
//   MOVING:   two 256 KB pieces from free PSRAM, a spare left (the room made once more first, if that's allowed)
//   STILL:    the face holds the frame it shows and lends its other block (one piece), a second from PSRAM if it fits
//   MOVING:   smaller pieces from free PSRAM (the ladder, 128 KB down to 4 KB), the face untouched
//   BORROWED: the face's frames borrowed (it couldn't hold a still), the old ladder from any PSRAM
typedef enum { OTA_FACE_MOVING = 0, OTA_FACE_STILL = 1, OTA_FACE_BORROWED = 2 } ota_face_path_t;
typedef struct {
    void *(*room)(size_t n);     // from free PSRAM only, a spare left; never the face's held frames (NULL: no room)
    void (*make_room)(void);     // once, after the first try missed (NULL: none)
    bool (*still)(void);         // the face holds its shown frame and lends its other block; false: it can't
    void *(*lent)(size_t n);     // the lent block (NULL: it didn't come)
    bool (*borrow)(void);        // the face's frames borrowed; false: not now
    void *(*any)(size_t n);      // any PSRAM, a free frame block first (the old ladder's ask)
    void (*drop)(void *p);
} ota_face_ops_t;
// Returns the piece size (0: none; *buf NULL). *path, *lent (the still's block asked: give it back), *borrowed set
int ota_face_take(const ota_face_ops_t *o, char **buf, char **buf2, int *path, bool *lent, bool *borrowed);
const char *ota_face_path_name(int path);   // the log line's end
