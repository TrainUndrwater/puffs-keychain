// One "mem" line: internal free/low/largest, PSRAM free/largest, and the big-block pool's held bytes when the
// build has the pool
// Any task; once per step, never per frame.
#pragma once
void mem_note(const char *where);
#define MEM_MAP_MIN (32 * 1024)
#define MEM_MAP_PIECE 90
void mem_map(const char *where);   // PSRAM's blocks of MEM_MAP_MIN or more, in address order (sizes only)
void mem_census(const char *where);   // who holds PSRAM, by kind
#include <stdbool.h>
bool mem_in_program(unsigned w);   // a word that points into the program: the ELF names it
