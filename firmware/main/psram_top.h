#pragma once
// PSRAM from the top of its highest free block (psram_top_logic.h): for pieces that are freed and taken again
#include <stddef.h>
#include <stdbool.h>
void *psram_top_alloc(size_t n);   // as heap_caps_malloc(n, MALLOC_CAP_SPIRAM) (may hold a little more); heap_caps_free
bool psram_top_filling(void);      // this task's filler is out: its failed ask isn't a real one (mem_rescue)
// PSRAM only when PSRAM's largest piece holds n with spare left, else NULL: never a failed ask (each one gives away
// mem_rescue's last-resort block; 27 Dec 16:56, 9 and 18 failed asks of 128 KB and 47 KB before the freeze)
void *psram_malloc_if_room(size_t n, size_t spare);
#define PSRAM_ROOM_SPARE (16 * 1024)
