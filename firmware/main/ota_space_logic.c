#include "ota_space_logic.h"
#include "ota_inuse_logic.h"
#include <stdio.h>

int ota_piece_size(int step)
{
    if (step < 0 || OTA_PIECE_BIG >> step < OTA_PIECE_MIN) return 0;
    return OTA_PIECE_BIG >> step;
}

int ota_take_pieces(ota_get_fn get, ota_drop_fn drop, char **buf, char **buf2)
{
    *buf = *buf2 = NULL;
    for (int i = 0; ota_piece_size(i); i++) {
        int n = ota_piece_size(i);
        char *a = get((size_t)n + 1);
        if (!a) continue;
        char *b = get((size_t)n + 1);
        if (!b && n == OTA_PIECE_BIG) { drop(a); continue; }   // one big alone: two smaller overlap instead
        *buf = a;
        *buf2 = b;
        return n;
    }
    return 0;
}

const char *ota_refuse(char *buf, size_t n, bool push, int64_t idle_ms, bool screen_awake, bool music_open, bool live_busy,
                       bool talk_busy, bool clip_playing, bool note_recording)
{
    if (!buf || !n) return NULL;
    // 27 Dec: no 2-minute wait after a touch for ANY install (theirs or ours): only a call, talking or
    // recording, a clip playing, or a finger down this instant refuse it (push or not; music open no longer refuses)
    (void)push; (void)screen_awake; (void)music_open;
    if (live_busy) snprintf(buf, n, "in use: a call");
    else if (talk_busy || note_recording) snprintf(buf, n, "in use: talking or recording");
    else if (clip_playing) snprintf(buf, n, "in use: a camera clip playing");
    else if (idle_ms >= 0 && idle_ms < OTA_FINGER_MS) snprintf(buf, n, "in use: a finger down");
    else return NULL;
    return buf;
}

bool ota_take_room_all(bool push, bool screen_awake, int64_t idle_ms)
{
    return push || !screen_awake || idle_ms >= OTA_INUSE_TOUCH_MS;
}

bool ota_restart_for_room(bool have_piece, bool restarted_for_it, bool busy)
{
    return !have_piece && !restarted_for_it && !busy;
}

int ota_face_take(const ota_face_ops_t *o, char **buf, char **buf2, int *path, bool *lent, bool *borrowed)
{
    *buf = *buf2 = NULL;
    *path = OTA_FACE_MOVING;
    *lent = *borrowed = false;
    const size_t big = (size_t)OTA_PIECE_BIG + 1;
    for (int pass = 0; pass < 2; pass++) {   // two 256 KB from free PSRAM: the face keeps moving
        char *a = o->room(big), *b = a ? o->room(big) : NULL;
        if (a && b) { *buf = a; *buf2 = b; return OTA_PIECE_BIG; }
        o->drop(b);
        o->drop(a);
        if (!o->make_room) break;
        if (pass == 0) o->make_room();
    }
    if (o->still()) {   // the face holds its frame (a still, never empty) and lends the other block
        *lent = true;
        char *a = o->lent(big);
        if (a) {
            *path = OTA_FACE_STILL;
            *buf = a;
            *buf2 = o->room(big);   // overlapped if it fits, else one piece
            return OTA_PIECE_BIG;
        }
    }
    if (*lent) *path = OTA_FACE_STILL;
    int n = ota_take_pieces(o->room, o->drop, buf, buf2);   // smaller pieces, the face as it is
    if (n) return n;
    if (o->borrow()) { *borrowed = true; *path = OTA_FACE_BORROWED; }   // the last resort
    return ota_take_pieces(o->any, o->drop, buf, buf2);
}

const char *ota_face_path_name(int path)
{
    return path == OTA_FACE_STILL ? "face still" : path == OTA_FACE_BORROWED ? "borrowed" : "face kept moving";
}
