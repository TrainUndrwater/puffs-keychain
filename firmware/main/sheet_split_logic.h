// A sheet's motion split in two (28 Dec): the first frame's wait (a cold build of Messages' rows, its picture) apart
// from the animation after it, so a slow first frame no longer reads as low fps. Pure, host-tested (test_sheet_split.py)
#pragma once
#include <stdint.h>

// frames drawn from t0_us (the motion's start) to end_us; f1_us: when the first finished (0: none). *first_ms: the
// first frame's wait; the fps of the frames after it over the time after it (0 with fewer than two frames)
float sheet_split(int frames, int64_t t0_us, int64_t f1_us, int64_t end_us, int *first_ms);
