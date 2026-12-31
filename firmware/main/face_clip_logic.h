// face_clip_logic.h: which of a face's states play the same clip, told by the files' size and first bytes (header and first frame).
// A state without a file plays idle's. Host-tested (tests/host/test_face_clip.py)
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define FACE_CLIP_HEAD 1024
typedef struct { uint32_t size; uint16_t n; uint8_t head[FACE_CLIP_HEAD]; } face_clip_id_t;   // n 0: no file
static inline int face_clips(const face_clip_id_t *id, int states, int idle, int8_t *clip)   // clip: the first state with the same one; how many there are
{
    int own = 0;
    for (int i = 0; i < states; i++) {
        const face_clip_id_t *a = id[i].n ? &id[i] : &id[idle];
        clip[i] = (int8_t)i;
        for (int k = 0; k < i && clip[i] == i; k++) {
            const face_clip_id_t *b = id[k].n ? &id[k] : &id[idle];
            if (a == b || (a->size == b->size && a->n == b->n && !memcmp(a->head, b->head, a->n))) clip[i] = clip[k];
        }
        own += clip[i] == i;
    }
    return own;
}
static inline bool face_same_clip(const int8_t *clip, int from, int to) { return clip[from] == clip[to]; }
