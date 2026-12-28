#include "sprites_lend.h"

// The pal's frames are lent while anyone holds them; each holder its own bit (26 Dec)
unsigned spr_lend_next(unsigned was, unsigned who, bool on, bool active)
{
    if (on && !active) return was;   // a pal not playing lends nothing; giving back always goes through
    return on ? was | who : was & ~who;
}

// One frame block lent, the other kept on screen (27 Dec)
bool spr_one_ok(bool two_own, size_t cap, size_t need) { return two_own && need > 0 && cap >= need; }
int spr_one_slot(int shown) { return shown == 0 || shown == 1 ? shown ^ 1 : -1; }
