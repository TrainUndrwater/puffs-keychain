#include "plug_logic.h"

bool plug_in_edge(plug_t *p, bool usb, int64_t now_ms)
{
    if (p->in < 0) { p->in = usb; return false; }             // boot: already in is no plug-in
    if (usb == p->in) { p->next = -1; return false; }         // no change, or it bounced back
    if (p->next < 0) { p->next = usb; p->since = now_ms; return false; }
    if (now_ms - p->since < PLUG_SETTLE_MS) return false;
    p->in = usb;
    p->next = -1;
    return usb;
}

bool plug_buzz_ok(bool plugged_edge, bool quiet, bool hlab_showing, bool busy, int64_t now_ms, int64_t last_ms)
{
    if (!plugged_edge || quiet || hlab_showing || busy) return false;
    return last_ms < 0 || now_ms - last_ms >= PLUG_BUZZ_GAP_MS;
}
