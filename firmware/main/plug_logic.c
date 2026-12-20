#include "plug_logic.h"

bool plug_buzz_ok(bool plugged_edge, bool quiet, bool hlab_showing, bool busy, int64_t now_ms, int64_t last_ms)
{
    if (!plugged_edge || quiet || hlab_showing || busy) return false;
    return last_ms < 0 || now_ms - last_ms >= PLUG_BUZZ_GAP_MS;
}
