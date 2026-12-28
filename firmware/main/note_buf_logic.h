#pragma once
// The recording's stream buffer (audio.c, capture -> writer), taken only while a file records (27 Dec: 256 KB of PSRAM
// held from boot, idle except during a voice note). Recording must never fail to start: the largest step that fits
// PSRAM's largest free piece, stepping down; none fits -> the caller's rescue (mem_rescue_give + bigbuf_trim_all),
// then 64 KB once. Only sizes that fit are asked for: a failed ask of 4 KB or more trips mem_rescue by itself.
// Any size works for the writer: one message is at most NOTE_BUF_MSG_MAX bytes, far under the smallest step, and the
// capture side drops (and counts) a frame it can't fit rather than wait. Pure: tests/host/test_note_buf_lazy.py
#include <stdbool.h>
#include <stddef.h>

#define NOTE_BUF_STEPS 5
static const unsigned NOTE_BUF_STEP_KB[NOTE_BUF_STEPS] = { 256, 192, 128, 96, 64 };
#define NOTE_BUF_MIN_KB 64
#define NOTE_BUF_SLACK  1024   // the control block, beside the storage, and a little room

// the largest step at or under below_kb (0: no cap) that fits a free piece of largest bytes, or 0
static inline unsigned note_buf_pick_kb(size_t largest, unsigned below_kb)
{
    for (int i = 0; i < NOTE_BUF_STEPS; i++) {
        unsigned kb = NOTE_BUF_STEP_KB[i];
        if (below_kb && kb > below_kb) continue;
        if ((size_t)kb * 1024 + NOTE_BUF_SLACK <= largest) return kb;
    }
    return 0;
}

typedef struct {
    size_t (*largest)(void *ctx);                // PSRAM's largest free piece now
    void *(*take)(void *ctx, size_t bytes);      // the buffer, or NULL
    void (*rescue)(void *ctx);                   // give back what can be given (may be NULL: no rescue)
    void *ctx;
} note_buf_ops_t;

// The buffer, its size in *kb and whether the rescue ran; NULL (kb 0) only if even 64 KB after the rescue failed
static inline void *note_buf_take(const note_buf_ops_t *o, unsigned *kb, bool *rescued)
{
    *kb = 0;
    *rescued = false;
    unsigned below = 0;
    for (;;) {
        unsigned k = note_buf_pick_kb(o->largest(o->ctx), below);
        if (!k) break;
        void *b = o->take(o->ctx, (size_t)k * 1024);
        if (b) { *kb = k; return b; }
        if (k == NOTE_BUF_MIN_KB) break;
        below = k - 1;   // it fit but wasn't had (taken meanwhile): the next step down
    }
    if (!o->rescue) return NULL;
    o->rescue(o->ctx);
    *rescued = true;
    void *b = o->take(o->ctx, (size_t)NOTE_BUF_MIN_KB * 1024);
    if (b) *kb = NOTE_BUF_MIN_KB;
    return b;
}

#define NOTE_BUF_MSG_MAX (4 + 4 + 4096)   // a message buffer's length word + msg_hdr_t + MSG_MAX_PAYLOAD
_Static_assert(NOTE_BUF_MSG_MAX * 8 < NOTE_BUF_MIN_KB * 1024, "the smallest buffer holds many messages");
