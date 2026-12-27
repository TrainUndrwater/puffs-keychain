// The freeze guard's snapshot: see freeze_snap.h
#include "freeze_snap.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_private/freertos_debug.h"   // uxTaskGetSnapshotAll
#include "esp_debug_helpers.h"            // esp_backtrace_get_next_frame
#include "xtensa_context.h"               // XtExcFrame
#include "esp_attr.h"

#define SNAP_MAGIC 0x5AF20CE5u
typedef struct {
    char name[12];
    char state;   // R running (no PC: it was on a core), B blocked, r ready, S suspended, D deleted, - not found
    uint32_t pc[FREEZE_SNAP_PCS];
} snap_t;
static RTC_NOINIT_ATTR uint32_t s_magic, s_frames;
static RTC_NOINIT_ATTR snap_t s_snap[FREEZE_SNAP_TASKS];
EXT_RAM_BSS_ATTR static TaskSnapshot_t s_all[64];

static uint32_t pc_of(uint32_t pc) { return pc ? (pc & 0x3fffffffu) | 0x40000000u : 0; }   // the window bits off

void freeze_snap_take(uint32_t lvgl_frames_while_stuck)
{
    memset(s_snap, 0, sizeof(s_snap));
    s_frames = lvgl_frames_while_stuck;
    TaskHandle_t run0 = xTaskGetCurrentTaskHandleForCore(0), run1 = xTaskGetCurrentTaskHandleForCore(1);
    vTaskSuspendAll();
    UBaseType_t n = uxTaskGetSnapshotAll(s_all, sizeof(s_all) / sizeof(s_all[0]), NULL);
    for (int t = 0; t < FREEZE_SNAP_TASKS; t++) {
        snap_t *s = &s_snap[t];
        strlcpy(s->name, FREEZE_SNAP_NAMES[t], sizeof(s->name));
        s->state = '-';
        for (UBaseType_t i = 0; i < n; i++) {
            TaskHandle_t h = (TaskHandle_t)s_all[i].pxTCB;
            const char *nm = pcTaskGetName(h);
            if (!nm || strcmp(nm, FREEZE_SNAP_NAMES[t])) continue;
            if (h == run0 || h == run1) { s->state = 'R'; break; }   // on a core now: its saved frame is stale
            eTaskState st = eTaskGetState(h);
            s->state = st == eBlocked ? 'B' : st == eReady ? 'r' : st == eSuspended ? 'S' : st == eDeleted ? 'D' : '?';
            const XtExcFrame *f = (const XtExcFrame *)s_all[i].pxTopOfStack;
            esp_backtrace_frame_t fr = { .pc = f->pc, .sp = f->a1, .next_pc = f->a0 };
            s->pc[0] = pc_of(fr.pc);
            for (int k = 1; k < FREEZE_SNAP_PCS && fr.next_pc && esp_backtrace_get_next_frame(&fr); k++) s->pc[k] = pc_of(fr.pc);
            break;
        }
    }
    xTaskResumeAll();
    s_magic = SNAP_MAGIC;
}

void freeze_snap_report(void (*put)(const char *line))
{
    if (s_magic != SNAP_MAGIC) return;
    s_magic = 0;
    char line[160];
    snprintf(line, sizeof(line), "freeze: LVGL drew %lu frames while the loop was stuck (0: LVGL itself stuck)", (unsigned long)s_frames);
    if (put) put(line);
    for (int t = 0; t < FREEZE_SNAP_TASKS; t++) {
        s_snap[t].name[sizeof(s_snap[t].name) - 1] = 0;
        freeze_snap_line(line, sizeof(line), s_snap[t].name, s_snap[t].state, s_snap[t].pc, FREEZE_SNAP_PCS);
        if (put) put(line);
    }
}
