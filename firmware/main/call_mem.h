// call_mem.h: who takes internal RAM during a call (30 Dec: 7 KB left as a talk connected, and no log could say what held it).
// While a call (or a practice call) is on, each internal block of CALL_MEM_MIN or more taken since it began is noted with its
// task's name; at the moment they add up to the most, that list is kept, and one or two lines say it as the call ends.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#define CALL_MEM_MIN 512
#define CALL_MEM_N   64
typedef struct { void *p; unsigned size; char who[12]; } call_mem_t;   // p NULL: free
// one line of them, by task, the most first: "live 16K/2, nest 9K/1". Returns how many tasks it names (for tests, no ESP code)
int call_mem_line(const call_mem_t *e, int n, char *out, size_t on);
void call_mem_begin(void);
void call_mem_end(const char *what);   // logs, and stops noting
