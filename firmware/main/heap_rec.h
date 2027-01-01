// heap_rec.h: the real order of PSRAM's takes and frees through a talk (31 Dec: its largest free piece went 896 -> 192 KB over a
// day's talks with 1.3 MB free, and a made-up replay turned on 16 bytes of layout). Sizes, addresses, times; never contents.
// Pieces of HR_BIG_MIN and more one by one; smaller ones added up by 100 ms and by 64 KB of the heap. One block of memory, taken
// for the talk (call_mem.c). Read back by tools/heap_rec_read.py. Pure: tests/host/test_heap_rec.py
#pragma once
#include <stddef.h>
#include <stdint.h>

#define HR_BIG_MIN   8192   // (2048: two talks' 524 smaller than this or not, and 943 lost, 31 Dec)
#define HR_BIG       560    // pieces kept; the first of a talk, as a replay needs them, and room left for what comes after it
#define HR_BIG_AFTER 170    // ...this much of it
#define HR_HOLES     64     // free pieces said at the start and at the end, each
#define HR_HOLE_MIN  4096
#define HR_CUR       192    // small ones' sums since the last hr_fold (two of these: one fills while the other is folded)
#define HR_SUMS      640    // ...and folded; when they run short, the older windows get twice as long
#define HR_REGIONS   128    // of 64 KB: 8 MB
#define HR_CODE      0x42000000u
#define HR_OWN       1024   // pieces taken since the start, by address (one that lands on another's place takes it)
#define HR_TASKS     24
#define HR_PC        3      // return addresses kept of each
#define HR_NEAR      8      // pieces named one by one: those in the two places that keep the biggest free ones apart
#define HR_LINES     56     // in the log, at most: with "hr 1", "hr 2", two for who stands and HR_NEAR, 68
#define HR_LINE_N    14     // records a line, 11 characters each: with batlog's time under its 200

enum { HR_ALLOC, HR_FREE, HR_AGAIN, HR_MARK };              // HR_AGAIN: the take and free just before it, `at` times more, till t
enum { HR_START = 1, HR_END, HR_LAST };                     // marks. HR_FREE before the first HR_START, and all after HR_LAST: free pieces

typedef struct { uint16_t w; uint8_t r; uint16_t a, f; int32_t net; } hr_sum_t;   // window (100 ms), region, takes, frees, bytes
typedef struct {
    uint64_t big[HR_BIG];                                   // t:20 ms, at:21 (4 B), size:21 (4 B), op:2, from the top
    hr_sum_t cur[2][HR_CUR], sum[HR_SUMS];
    uint32_t own[HR_OWN];                                   // at:21, task + 1:5
    uint32_t pc[HR_OWN][2];                                 // its HR_PC callers, 21 bits each (the program's 4 MB from HR_CODE, by 2)
    uint8_t last[HR_REGIONS];                               // that region's newest in cur[half], + 1
    struct { const void *h; char name[12]; } task[HR_TASKS];
    uintptr_t base;                                         // the heap's start, down to 64 KB
    int n, cur_n, half, sum_n, step;                        // step: windows of step x 100 ms (sum[])
    unsigned lost_a, lost_f, lost_sum, again;               // no room for them (a talk's first lost at lost_ms)
    uint32_t lost_ms;
    int most;                                               // of big[] for now: the talk's part, then all but the last free pieces
} hr_t;

void hr_init(hr_t *r);
void hr_from(hr_t *r, uintptr_t heap_start);                // before anything is noted
void hr_mark(hr_t *r, uint32_t ms, int what);
void hr_hole(hr_t *r, uint32_t ms, uintptr_t p, size_t size);
int hr_task(hr_t *r, const void *handle, const char *name);  // its number, or -1 when all are taken
void hr_alloc(hr_t *r, uint32_t ms, uintptr_t p, size_t size, int task);
void hr_free(hr_t *r, uint32_t ms, uintptr_t p, size_t size);
void hr_from_code(hr_t *r, uintptr_t p, const uint32_t *pc);   // after hr_alloc: who asked for it (HR_PC, 0: none)
int hr_code(const hr_t *r, uintptr_t p, char *out, size_t n);  // " 4201abcd 4202...", how many; 0: taken before the start
int hr_swap(hr_t *r, int *n);                                // the half that filled and how many; the other one fills now (under the lock)
void hr_fold(hr_t *r, int half, int n);                      // that half into sum[] (nobody else writes there: no lock)
const char *hr_who(const hr_t *r, uintptr_t p);              // the task that took it since the start, or NULL
int hr_lines(hr_t *r);                                       // the sums shortened until all fits: how many lines
void hr_line(const hr_t *r, int i, char *out, size_t n);     // the i-th
