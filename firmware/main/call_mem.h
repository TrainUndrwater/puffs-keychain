// call_mem.h: who takes internal RAM during a call (30 Dec: 7 KB left as a talk connected, and no log could say what held it).
// While a call (or a practice call) is on, each internal block of CALL_MEM_MIN or more taken since it began is noted with its
// task's name; at the moment they add up to the most, that list is kept, and one or two lines say it as the call ends.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#define CALL_MEM_MIN 512
#define CALL_MEM_N   64
typedef struct { void *p; unsigned size; char who[12]; } call_mem_t;   // p NULL: free
// The lowest free since it began, under CALL_MEM_LOW: who held what then, and the biggest few with their callers (31 Dec: 16 KB as a
// practice's drawings were made, before its talk, and only talks were watched: a drawing being made is too). A copy each 1 KB lower
#define CALL_MEM_LOW    (24 * 1024)
#define CALL_MEM_PC     7      // return addresses, the heap's own first; blocks of CALL_MEM_PC_MIN and more (a Wi-Fi packet is less)
#define CALL_MEM_PC_MIN 2048
#define CALL_MEM_BIG    3
#define CALL_MEM_LINE   84     // with "live mem: held at the most: " under the use log's 112
#define CALL_MEM_NOTE   (48 * 1024)   // ...and noted from here: a practice says its lowest whatever it is
static inline bool call_mem_low(size_t left, size_t low) { return left < CALL_MEM_NOTE && (!low || left + 1024 <= low); }
// Said: really under it, or the heaps' own lowest are, summed ("low" in mem and tick lines: internal RAM is several heaps, and each
// one's lowest counts there whenever it was, so the sum can be lower than what was ever free; 31 Dec: 22 there, never under 24 at a take)
static inline bool call_mem_say(size_t low, size_t sum, size_t sum0, bool always)
{
    return low && (always || low < CALL_MEM_LOW || (sum < CALL_MEM_LOW && sum < sum0));
}
// the k-th biggest: "8.0K draw 4201abcd 4202...". false: no k-th
bool call_mem_big(const call_mem_t *e, const unsigned pc[][CALL_MEM_PC], int n, int k, char *out, size_t on);
// one line of them, by task, the most first: "live 16K/2, nest 9K/1". Returns how many tasks it names (for tests, no ESP code)
int call_mem_line(const call_mem_t *e, int n, char *out, size_t on);
void call_mem_begin(void);
void call_mem_end(const char *what);   // logs, and stops noting
// Outside a talk, noted as in one while any of these works, and said as the last ends or a talk begins
enum { CALL_MEM_DRAW = 1, CALL_MEM_GALLERY = 2, CALL_MEM_PRACTICE = 4 };   // a drawing made; Gallery's worker; a practice, its preparation too
void call_mem_watch(int who, bool on);
#define call_mem_draw(on) call_mem_watch(CALL_MEM_DRAW, on)

// The order of PSRAM's takes and frees, from a talk's start to CALL_REC_AFTER_MS after its end (31 Dec, heap_rec.h). CMakeLists.txt
// sets it (PUFFS_HEAP_REC) with the four heap calls it watches: --wrap, as psram_top_take.c's never reach the heap's own hooks and
// the free hook comes too late to know the size
#ifndef CALL_MEM_REC
#define CALL_MEM_REC 1
#endif
#define CALL_REC_AFTER_MS 25000
#define CALL_REC_FREE_KB  700    // nothing is noted with less of PSRAM free, or its largest piece under
#define CALL_REC_BLOCK_KB 128
#define CALL_REC_HEAP     (1024 * 1024)   // the heap that is noted is larger than this
void call_mem_poll(void (*say)(const char *));   // main loop, every 2 s: folds, ends, then writes a few lines at a time
void call_mem_boot(bool on);                     // start-up: who takes a block of 96 to 256 KB (off: said, those still there)
