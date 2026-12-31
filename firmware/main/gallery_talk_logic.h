// One line a talk about a drawing (tools/harness/gallery_talk.py reads it). Numbers only: never words, names or addresses.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
// GT_JOINED: a change asked while another was being made, both made at once. GT_AGAIN: one that waited is begun (it was
// counted when asked: the count its beginning adds is taken off)
typedef enum { GT_CHANGE, GT_LANDED, GT_WORDS, GT_FAILED, GT_JOINED, GT_AGAIN, GT_MAIL, GT_SENT, GT_DRAFT, GT_MAILFAIL, GT_N } gt_count_t;
typedef struct {
    uint32_t id;
    bool on, moving, practice;
    int64_t t0;                       // ms
    int msgs_ms;                      // Messages opened after it (-1: never)
    unsigned n[GT_N];
} gt_talk_t;
void gt_count(gt_talk_t *t, gt_count_t what);
const char *gt_end_word(const char *why, unsigned turns);   // how it ended, in one word, from the call's own reason
// "gtalk 12 still: hung-up t4 c3/2/1/0+0 e1/1/0/0 int 38/23 ps 454 bar 58 msgs 2.1": turns; changes asked/made/from
// words/failed+joined; emails asked/sent/drafted/failed (Puffs' own: the Mac counts its own); KB; fps; seconds
int gt_line(char *out, size_t n, const gt_talk_t *t, const char *how, unsigned turns, unsigned int_kb, unsigned blk_kb, unsigned ps_kb, int fps);
