#pragma once
// The log's last ~2 KB, kept in RTC memory over a freeze restart
// No card needed: the next boot puts them back in the log, marked.
#include <stddef.h>
#include <stdint.h>
#define BATLOG_TAIL_CAP 2048
// a line (with its '\n') into the ring at *at
void batlog_tail_add(char *ring, size_t cap, uint32_t *at, const char *line, size_t len);
// the ring as text, oldest first, from its first whole line; returns the length written to out
size_t batlog_tail_read(const char *ring, size_t cap, uint32_t at, char *out, size_t out_cap);
