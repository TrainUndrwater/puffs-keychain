// Voice chat (beta), v2: the record screen's pal moves (its listening row) at 250 px.
//
// Rung 2: the pal's listening frames are made smaller ONCE per pal, into a file beside its own
// (<pal>/vc250-listening.bin, rebuilt only when the pal's listening.bin changes), in a background
// task while nothing talks. While you talk they're streamed from the card into two 250 px buffers,
// like the home sprites, and only the pal's box redraws. No cache yet, or no room: the still.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

#define VCPAL_SIDE 250

void vcpal_check(const char *pal);            // at rest, not talking: makes the cache if it's missing
bool vcpal_start(void);                       // the record screen opens: streaming starts (false: the still)
const lv_image_dsc_t *vcpal_frame(void);      // the tick: a new frame to show, or NULL (lock held)
void vcpal_stop(void);                        // the record screen closes: logs "vpal: N fps"
bool vcpal_busy(void);                        // making the cache or streaming
bool vcpal_streaming(void);                   // streaming, or its task still letting go of its buffers
void vcpal_release(int timeout_ms);           // sync.c, before pal folders are renamed: the cache maker stops
