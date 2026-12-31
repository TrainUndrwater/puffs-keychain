// Music's own lines in battery.log (use_log.h), which can be read without a cable: what went wrong with the speakers,
// the Mac or a cover (29 Dec: they went to the serial port alone, and opening that restarts Puffs). Repeats are held
// back: the same line once in 10 minutes, with how many were held, and 20 in all in that time. What follows the first
// comma (how long, how much) doesn't make it another line. Never a room, a title, a link or an id in one.
#pragma once
void music_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // any task
