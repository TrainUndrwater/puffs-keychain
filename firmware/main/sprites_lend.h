// Who holds the pal's frames (SPR_LEND_* bits, sprites.h): host-tested (tests/host/test_pal_lend.py)
#pragma once
#include <stdbool.h>
#include <stddef.h>
unsigned spr_lend_next(unsigned was, unsigned who, bool on, bool active);
// 27 Dec: a camera alert's still in ONE of the face's two frame blocks, the face stopped on the frame it shows (no
// blank home before the player covers it). Only with two blocks of its own (not one shared), the one lent holding
// at least the picture's need (cap: bigbuf_cap; 0 for a block that isn't a frame block). Host-tested (test_alert_one_block.py)
bool spr_one_ok(bool two_own, size_t cap, size_t need);
int spr_one_slot(int shown);   // the buffer lent: the one not on screen; -1 when none has been shown yet
