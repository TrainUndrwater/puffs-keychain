#include "gallery_talk_logic.h"
#include <stdio.h>
#include <string.h>

void gt_count(gt_talk_t *t, gt_count_t what)
{
    if (!t->on || what >= GT_N) return;
    if (what == GT_AGAIN) { if (t->n[GT_CHANGE]) t->n[GT_CHANGE]--; }
    else t->n[what]++;
}
const char *gt_end_word(const char *why, unsigned turns)
{
    if (!why || !*why) return turns ? "hung-up" : "no-words";
    if (strstr(why, "quiet")) return "quiet";
    if (strstr(why, "minutes") || strstr(why, "as long as")) return "time-limit";
    if (strstr(why, "dropped") || strstr(why, "Lost") || strstr(why, "Wi-Fi")) return "dropped";
    if (strstr(why, "memory")) return "no-memory";
    return "error";
}
int gt_line(char *out, size_t n, const gt_talk_t *t, const char *how, unsigned turns, unsigned int_kb, unsigned blk_kb, unsigned ps_kb, int fps)
{
    char msgs[12] = "-", bar[12] = "-";
    if (t->msgs_ms >= 0) snprintf(msgs, sizeof(msgs), "%d.%d", t->msgs_ms / 1000 % 1000, t->msgs_ms / 100 % 10);
    if (fps > 0) snprintf(bar, sizeof(bar), "%d", fps);
    return snprintf(out, n, "gtalk %u %s%s: %s t%u c%u/%u/%u/%u+%u e%u/%u/%u/%u int %u/%u ps %u bar %s msgs %s", (unsigned)t->id,
                    t->moving ? "moving" : "still", t->practice ? " practice" : "", how, turns, t->n[GT_CHANGE], t->n[GT_LANDED], t->n[GT_WORDS],
                    t->n[GT_FAILED], t->n[GT_JOINED], t->n[GT_MAIL], t->n[GT_SENT], t->n[GT_DRAFT], t->n[GT_MAILFAIL], int_kb, blk_kb, ps_kb, bar, msgs);
}
